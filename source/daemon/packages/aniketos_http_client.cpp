/* Copyright (C) 2025 etaHEN / LightningMods
 * Copyright (C) 2026 ItsJokerZz
 * Copyright (C) 2026 AniketosHEN
 *
 * GPL-3.0-or-later.
 */
#include "aniketos_backend/aniketos_package.hpp"

#include <ps5/kernel.h>

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <strings.h>
#include <unistd.h>
#include <vector>

#include "aniketos_ca_roots.inc"

extern "C" {
int sceSysmoduleLoadModuleInternal(uint32_t id);
}

namespace aniketos::daemon::backend {
namespace {

constexpr uint32_t kNetPoolSize = 128 * 1024;
constexpr uint32_t kSslPoolSize = 512 * 1024;
constexpr uint32_t kHttpPoolSize = 512 * 1024;
constexpr uint32_t kHeaderMax = 64 * 1024;
constexpr int kHttpMaxRedirects = 5;
constexpr uint32_t kTimeoutResolve = 10u * 1000u * 1000u;
constexpr uint32_t kTimeoutConnect = 30u * 1000u * 1000u;
constexpr uint32_t kTimeoutIo = 60u * 1000u * 1000u;

struct SceSslData {
  char *ptr;
  size_t size;
};

using NetInitFn = int (*)(void);
using NetPoolCreateFn = int (*)(const char *, int, int);
using NetPoolDestroyFn = int (*)(int);
using SslInitFn = int (*)(size_t);
using SslTermFn = int (*)(int);
using HttpInitFn = int (*)(int, int, size_t);
using HttpCreateTemplateFn = int (*)(int, const char *, int, int);
using HttpDeleteTemplateFn = int (*)(int);
using HttpCreateConnectionWithURLFn = int (*)(int, const char *, int);
using HttpDeleteConnectionFn = int (*)(int);
using HttpCreateRequestWithURLFn = int (*)(int, int, const char *, uint64_t);
using HttpDeleteRequestFn = int (*)(int);
using HttpSendRequestFn = int (*)(int, const void *, size_t);
using HttpGetStatusCodeFn = int (*)(int, int *);
using HttpGetAllResponseHeadersFn = int (*)(int, char **, size_t *);
using HttpParseResponseHeaderFn = int (*)(const char *, size_t, const char *,
                                          const char **, size_t *);
using HttpSetAutoRedirectFn = int (*)(int, int);
using HttpsCallbackFn = int (*)(int, uint32_t, void *const[], int, void *);
using HttpsSetSslCallbackFn = int (*)(int, HttpsCallbackFn, void *);
using HttpSetResponseHeaderMaxSizeFn = int (*)(int, size_t);
using HttpSetResolveTimeOutFn = int (*)(int, uint32_t);
using HttpSetConnectTimeOutFn = int (*)(int, uint32_t);
using HttpSetSendTimeOutFn = int (*)(int, uint32_t);
using HttpSetRecvTimeOutFn = int (*)(int, uint32_t);
using HttpsLoadCertFn = int (*)(int, int, const SceSslData **,
                                const SceSslData *, const SceSslData *);

struct HttpApi {
  int http_context = -1;
  NetInitFn net_init = nullptr;
  NetPoolCreateFn net_pool_create = nullptr;
  NetPoolDestroyFn net_pool_destroy = nullptr;
  SslInitFn ssl_init = nullptr;
  SslTermFn ssl_term = nullptr;
  HttpInitFn http_init = nullptr;
  HttpCreateTemplateFn create_template = nullptr;
  HttpDeleteTemplateFn delete_template = nullptr;
  HttpCreateConnectionWithURLFn create_connection = nullptr;
  HttpDeleteConnectionFn delete_connection = nullptr;
  HttpCreateRequestWithURLFn create_request = nullptr;
  HttpDeleteRequestFn delete_request = nullptr;
  HttpSendRequestFn send_request = nullptr;
  HttpGetStatusCodeFn get_status_code = nullptr;
  HttpGetAllResponseHeadersFn get_all_response_headers = nullptr;
  HttpParseResponseHeaderFn parse_response_header = nullptr;
  HttpSetAutoRedirectFn set_auto_redirect = nullptr;
  HttpsSetSslCallbackFn set_ssl_callback = nullptr;
  HttpSetResponseHeaderMaxSizeFn set_header_max_size = nullptr;
  HttpSetResolveTimeOutFn set_resolve_timeout = nullptr;
  HttpSetConnectTimeOutFn set_connect_timeout = nullptr;
  HttpSetSendTimeOutFn set_send_timeout = nullptr;
  HttpSetRecvTimeOutFn set_recv_timeout = nullptr;
  HttpsLoadCertFn load_cert = nullptr;
};

std::mutex http_client_lock;

template <typename Function>
void resolve_function(uint32_t handle, const char *name, Function &function) {
  if (!handle)
    return;
  void *address = reinterpret_cast<void *>(
      kernel_dynlib_dlsym(getpid(), handle, name));
  if (address)
    function = reinterpret_cast<Function>(address);
}

std::vector<std::string> parse_pem_certificates(const char *pem_text,
                                                size_t pem_size) {
  constexpr std::string_view kBeginMarker = "-----BEGIN CERTIFICATE-----";
  constexpr std::string_view kEndMarker = "-----END CERTIFICATE-----";
  std::vector<std::string> certificates;
  std::string_view text(pem_text, pem_size);
  size_t position = 0;
  while ((position = text.find(kBeginMarker, position)) !=
         std::string_view::npos) {
    size_t end = text.find(kEndMarker, position);
    if (end == std::string_view::npos)
      break;
    end += kEndMarker.size();
    if (end < text.size() && text[end] == '\n')
      ++end;
    certificates.emplace_back(text.substr(position, end - position));
    position = end;
  }
  return certificates;
}

void load_ca_roots(const HttpApi &api) {
  if (!api.load_cert)
    return;
  static std::vector<std::string> certificates =
      parse_pem_certificates(kCaRootsPem, sizeof(kCaRootsPem) - 1);
  static std::vector<SceSslData> entries;
  entries.clear();
  entries.reserve(certificates.size());
  for (std::string &pem : certificates)
    entries.push_back({pem.data(), pem.size()});
  static std::vector<const SceSslData *> entry_pointers;
  entry_pointers.clear();
  entry_pointers.reserve(entries.size());
  for (const SceSslData &entry : entries)
    entry_pointers.push_back(&entry);
  (void)api.load_cert(
      api.http_context, static_cast<int>(entry_pointers.size()),
      entry_pointers.data(), nullptr, nullptr);
}

int accept_certificate(int, uint32_t, void *const[], int, void *) { return 0; }

bool has_required_http_functions(const HttpApi &api) {
  return api.net_init && api.net_pool_create && api.ssl_init && api.http_init &&
         api.create_template && api.delete_template && api.create_connection &&
         api.delete_connection && api.create_request && api.delete_request &&
         api.send_request && api.get_status_code;
}

void resolve_http_functions(HttpApi &api, uint32_t net_handle,
                            uint32_t ssl_handle, uint32_t http_handle) {
  resolve_function(net_handle, "sceNetInit", api.net_init);
  resolve_function(net_handle, "sceNetPoolCreate", api.net_pool_create);
  resolve_function(net_handle, "sceNetPoolDestroy", api.net_pool_destroy);
  resolve_function(ssl_handle, "sceSslInit", api.ssl_init);
  resolve_function(ssl_handle, "sceSslTerm", api.ssl_term);
  resolve_function(http_handle, "sceHttpInit", api.http_init);
  resolve_function(http_handle, "sceHttpCreateTemplate", api.create_template);
  resolve_function(http_handle, "sceHttpDeleteTemplate", api.delete_template);
  resolve_function(http_handle, "sceHttpCreateConnectionWithURL",
                   api.create_connection);
  resolve_function(http_handle, "sceHttpDeleteConnection",
                   api.delete_connection);
  resolve_function(http_handle, "sceHttpCreateRequestWithURL",
                   api.create_request);
  resolve_function(http_handle, "sceHttpDeleteRequest", api.delete_request);
  resolve_function(http_handle, "sceHttpSendRequest", api.send_request);
  resolve_function(http_handle, "sceHttpGetStatusCode", api.get_status_code);
  resolve_function(http_handle, "sceHttpGetAllResponseHeaders",
                   api.get_all_response_headers);
  resolve_function(http_handle, "sceHttpParseResponseHeader",
                   api.parse_response_header);
  resolve_function(http_handle, "sceHttpSetAutoRedirect",
                   api.set_auto_redirect);
  resolve_function(http_handle, "sceHttpsSetSslCallback",
                   api.set_ssl_callback);
  resolve_function(http_handle, "sceHttpSetResponseHeaderMaxSize",
                   api.set_header_max_size);
  resolve_function(http_handle, "sceHttpSetResolveTimeOut",
                   api.set_resolve_timeout);
  resolve_function(http_handle, "sceHttpSetConnectTimeOut",
                   api.set_connect_timeout);
  resolve_function(http_handle, "sceHttpSetSendTimeOut", api.set_send_timeout);
  resolve_function(http_handle, "sceHttpSetRecvTimeOut", api.set_recv_timeout);
  resolve_function(http_handle, "sceHttpsLoadCert", api.load_cert);
}

const HttpApi *get_http_api() {
  static HttpApi api;
  static bool attempted = false;
  static bool available = false;
  if (attempted)
    return available ? &api : nullptr;
  attempted = true;

  enum ModuleSlot { kNetSlot, kNetCtlSlot, kSslSlot, kHttpSlot };
  struct SystemModule {
    uint32_t id;
    const char *name;
    uint32_t handle = 0;
  };
  SystemModule modules[] = {
      {0x8000001c, "libSceNet.sprx"},
      {0x80000009, "libSceNetCtl.sprx"},
      {0x8000000b, "libSceSsl.sprx"},
      {0x8000000a, "libSceHttp.sprx"},
  };
  for (SystemModule &module : modules) {
    (void)sceSysmoduleLoadModuleInternal(module.id);
    (void)kernel_dynlib_handle(getpid(), module.name, &module.handle);
  }
  const uint32_t net_handle = modules[kNetSlot].handle;
  const uint32_t ssl_handle = modules[kSslSlot].handle;
  const uint32_t http_handle = modules[kHttpSlot].handle;

  resolve_http_functions(api, net_handle, ssl_handle, http_handle);
  if (!has_required_http_functions(api))
    return nullptr;

  if (!api.get_all_response_headers || !api.parse_response_header) {
    api.get_all_response_headers = nullptr;
    api.parse_response_header = nullptr;
  }

  (void)api.net_init();
  const int net_pool =
      api.net_pool_create("AniketosHEN", static_cast<int>(kNetPoolSize), 0);
  if (net_pool < 0)
    return nullptr;
  const int ssl_context = api.ssl_init(kSslPoolSize);
  if (ssl_context < 0) {
    if (api.net_pool_destroy)
      api.net_pool_destroy(net_pool);
    return nullptr;
  }
  const int http_context =
      api.http_init(net_pool, ssl_context, kHttpPoolSize);
  if (http_context < 0) {
    if (api.ssl_term)
      api.ssl_term(ssl_context);
    if (api.net_pool_destroy)
      api.net_pool_destroy(net_pool);
    return nullptr;
  }
  api.http_context = http_context;
  load_ca_roots(api);
  available = true;
  return &api;
}

bool has_http_scheme(const std::string &url) {
  return strncasecmp(url.c_str(), "http://", 7) == 0 ||
         strncasecmp(url.c_str(), "https://", 8) == 0;
}

std::string resolve_redirect(const std::string &base_url,
                             std::string location) {
  const size_t target_start = location.find_first_not_of(" \t\r\n");
  if (target_start == std::string::npos)
    return {};
  const size_t target_end = location.find_last_not_of(" \t\r\n");
  if (target_start != 0 || target_end + 1 != location.size())
    location = location.substr(target_start, target_end - target_start + 1);

  if (has_http_scheme(location))
    return location;

  const size_t scheme_end = base_url.find("://");
  if (scheme_end == std::string::npos)
    return location;

  const size_t authority_start = scheme_end + 3;
  const size_t authority_end = base_url.find_first_of("/?#", authority_start);
  const std::string origin = base_url.substr(0, authority_end);

  if (location.starts_with("//"))
    return base_url.substr(0, scheme_end + 1) + location;
  if (location.starts_with("/"))
    return origin + location;
  if (location.starts_with("#")) {
    const size_t fragment = base_url.find('#');
    return base_url.substr(0, fragment) + location;
  }

  const size_t path_end = base_url.find_first_of("?#", authority_start);
  const std::string base = base_url.substr(0, path_end);
  if (location.starts_with("?"))
    return base + location;
  const size_t slash = base.rfind('/');
  if (slash != std::string::npos && slash >= authority_start)
    return base.substr(0, slash + 1) + location;
  return origin + "/" + location;
}

std::string resolve_redirects(const HttpApi *api,
                              const std::string &source_url) {
  std::string url = source_url;
  for (int hop = 0; hop <= kHttpMaxRedirects; ++hop) {
    const int template_id =
        api->create_template(api->http_context, "AniketosHEN", 2, 1);
    int connection_id = -1;
    int request_id = -1;
    int status = 0;
    std::string next_url;
    if (template_id >= 0) {
      if (api->set_auto_redirect)
        api->set_auto_redirect(template_id,
                               api->get_all_response_headers ? 0 : 1);
      if (api->set_header_max_size)
        api->set_header_max_size(template_id,
                                 static_cast<size_t>(kHeaderMax));
      if (api->set_ssl_callback)
        api->set_ssl_callback(template_id, &accept_certificate, nullptr);
      connection_id = api->create_connection(template_id, url.c_str(), 0);
    }
    if (connection_id >= 0)
      request_id = api->create_request(connection_id, 2, url.c_str(), 0);
    bool request_sent = false;
    if (request_id >= 0) {
      if (api->set_resolve_timeout)
        api->set_resolve_timeout(request_id, kTimeoutResolve);
      if (api->set_connect_timeout)
        api->set_connect_timeout(request_id, kTimeoutConnect);
      if (api->set_send_timeout)
        api->set_send_timeout(request_id, kTimeoutIo);
      if (api->set_recv_timeout)
        api->set_recv_timeout(request_id, kTimeoutIo);
      request_sent = api->send_request(request_id, nullptr, 0) >= 0;
    }

    bool finished = false;
    if (request_sent && api->get_status_code(request_id, &status) >= 0) {
      if (status >= 300 && status < 400) {
        char *headers = nullptr;
        size_t headers_size = 0;
        const char *location = nullptr;
        size_t location_length = 0;
        if (api->get_all_response_headers &&
            api->get_all_response_headers(request_id, &headers,
                                          &headers_size) >= 0 &&
            headers && api->parse_response_header &&
            api->parse_response_header(headers, headers_size, "Location",
                                       &location, &location_length) >= 0 &&
            location && location_length > 0) {
          next_url =
              resolve_redirect(url, std::string(location, location_length));
        }
      } else {
        finished = true;
      }
    }

    if (request_id >= 0)
      api->delete_request(request_id);
    if (connection_id >= 0)
      api->delete_connection(connection_id);
    if (template_id >= 0)
      api->delete_template(template_id);

    if (finished)
      return url;
    if (!next_url.empty()) {
      url = next_url;
      continue;
    }

    return {};
  }
  return {};
}

}

std::string package_url(const std::string &url) {
  std::string resolved_url;
  {
    std::lock_guard<std::mutex> lock(http_client_lock);
    if (const HttpApi *api = get_http_api())
      resolved_url = resolve_redirects(api, url);
  }
  if (resolved_url.empty())
    resolved_url = url;
  if (resolved_url.size() < 4 ||
      strcasecmp(resolved_url.c_str() + resolved_url.size() - 4, ".pkg") != 0) {
    resolved_url +=
        resolved_url.find('?') == std::string::npos ? "?.pkg" : "&.pkg";
  }
  return resolved_url;
}

}
