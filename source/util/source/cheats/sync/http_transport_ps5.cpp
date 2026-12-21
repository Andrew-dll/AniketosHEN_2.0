#include <aniketos/distribution.h>
#include "cheats/sync/http_transport_ps5.hpp"
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <string>

#if !defined(ANIKETOS_HOST_TEST)
#include <curl/curl.h>

extern "C" {
__asm__(
    ".pushsection .rodata\n"
    ".balign 1\n"
    ".global aniketos_curl_ca_bundle_start\n"
    "aniketos_curl_ca_bundle_start:\n"
    ".incbin \"" ANIKETOS_CURL_CA_BUNDLE "\"\n"
    ".global aniketos_curl_ca_bundle_end\n"
    "aniketos_curl_ca_bundle_end:\n"
    ".popsection\n");
extern const unsigned char aniketos_curl_ca_bundle_start[];
extern const unsigned char aniketos_curl_ca_bundle_end[];
}
#endif

namespace aniketos::cheats::sync {
namespace {

const char *url_host(const char *url) {
  if (!url) {
    return nullptr;
  }
  if (std::strncmp(url, "https://", 8) == 0) {
    return url + 8;
  }
  if (std::strncmp(url, "http://", 7) == 0) {
    return url + 7;
  }
  return nullptr;
}

char ascii_lower(char ch) {
  return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : ch;
}

bool host_matches(const char *host, const char *allowed_host, size_t len) {
  for (size_t i = 0; i < len; ++i) {
    if (ascii_lower(host[i]) != ascii_lower(allowed_host[i])) {
      return false;
    }
  }
  return true;
}

bool host_allowed(const char *url, const char *allowed_host) {
  const char *host = url_host(url);
  if (!host) {
    return false;
  }
  const char *end = host;
  while (*end && *end != '/' && *end != '?' && *end != '#') {
    const unsigned char ch = static_cast<unsigned char>(*end);
    if (ch <= 0x20 || ch == 0x7f || *end == '@' || *end == '\\') {
      return false;
    }
    ++end;
  }
  const char *colon = nullptr;
  for (const char *p = host; p < end; ++p) {
    if (*p == ':') {
      if (colon) {
        return false;
      }
      colon = p;
    }
  }
  const char *host_end = end;
  if (colon) {
    if (colon == host || colon + 1 == end) {
      return false;
    }
    for (const char *p = colon + 1; p < end; ++p) {
      if (*p < '0' || *p > '9') {
        return false;
      }
    }
    host_end = colon;
  }
  const size_t host_len = static_cast<size_t>(host_end - host);
  if (host_len == 0) {
    return false;
  }
  if (!allowed_host || !allowed_host[0]) {
    return true;
  }
  const size_t allowed_len = std::strlen(allowed_host);
  if (host_len == allowed_len &&
      host_matches(host, allowed_host, allowed_len)) {
    return true;
  }
  return host_len > allowed_len + 1 &&
         host[host_len - allowed_len - 1] == '.' &&
         host_matches(host + host_len - allowed_len, allowed_host,
                      allowed_len);
}

#if !defined(ANIKETOS_HOST_TEST)
constexpr long kX509CertNotYetValid = 9;
constexpr long kX509CertHasExpired = 10;
constexpr int kUnreportedPercent = -2;
constexpr size_t kProgressByteStep = 1024 * 1024;

extern "C" int sceNetInit(void);

struct CurlXfer {
  const std::function<SyncStatus(const void *, size_t)> *on_data = nullptr;
  HttpProgressFn on_progress = nullptr;
  void *progress_user = nullptr;
  SyncCancelFn should_cancel = nullptr;
  void *cancel_user = nullptr;
  SyncStatus st = SyncStatus::Ok;
  size_t bytes = 0;
  size_t max_body_bytes = 0;
  size_t last_progress_bytes = 0;
  int last_progress_percent = kUnreportedPercent;
};

size_t curl_size(curl_off_t value) {
  return value > 0 ? static_cast<size_t>(value) : 0;
}

extern "C" int aniketos_curl_xferinfo(void *userdata, curl_off_t download_total,
                                      curl_off_t download_now, curl_off_t,
                                      curl_off_t) {
  auto *xfer = static_cast<CurlXfer *>(userdata);
  if (!xfer) {
    return 0;
  }
  if (xfer->should_cancel && xfer->should_cancel(xfer->cancel_user)) {
    xfer->st = SyncStatus::Cancelled;
    return 1;
  }
  if (!xfer->on_progress) {
    return 0;
  }

  const size_t received = curl_size(download_now);
  const size_t total = curl_size(download_total);
  int percent = -1;
  if (total > 0) {
    const unsigned long long scaled =
        (static_cast<unsigned long long>(received) * 100ull) / total;
    percent = static_cast<int>(scaled > 100ull ? 100ull : scaled);
  }
  const bool report_percent =
      percent >= 0 && percent != xfer->last_progress_percent;
  const bool report_bytes =
      percent < 0 &&
      (xfer->last_progress_percent == kUnreportedPercent ||
       (received >= xfer->last_progress_bytes &&
        received - xfer->last_progress_bytes >= kProgressByteStep));
  if (report_percent || report_bytes) {
    xfer->last_progress_percent = percent;
    xfer->last_progress_bytes = received;
    xfer->on_progress(received, total, xfer->progress_user);
  }
  return 0;
}

extern "C" size_t aniketos_curl_write(char *ptr, size_t size, size_t nmemb,
                                      void *userdata) {
  auto *xfer = static_cast<CurlXfer *>(userdata);
  if (size != 0 && nmemb > std::numeric_limits<size_t>::max() / size) {
    if (xfer) {
      xfer->st = SyncStatus::Protocol;
    }
    return 0;
  }
  const size_t n = size * nmemb;
  if (!xfer) {
    return n;
  }
  if (xfer->max_body_bytes != 0 &&
      (xfer->bytes > xfer->max_body_bytes ||
       n > xfer->max_body_bytes - xfer->bytes)) {
    xfer->st = SyncStatus::Protocol;
    return 0;
  }
  xfer->bytes += n;
  if (xfer->on_data && n > 0) {
    xfer->st = (*xfer->on_data)(ptr, n);
    if (xfer->st != SyncStatus::Ok) {
      return 0;
    }
  }
  return n;
}

bool ensure_curl() {
  static const bool ready = [] {
    (void)sceNetInit();
    return curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK;
  }();
  return ready;
}
#endif

}

SyncStatus Ps5HttpTransport::perform(
    const HttpRequest &req,
    const std::function<SyncStatus(const void *, size_t)> &on_data) {
  if (!host_allowed(req.url, req.host_allow)) {
    return SyncStatus::Rejected;
  }
#if defined(ANIKETOS_HOST_TEST)
  (void)on_data;
  return SyncStatus::Unavailable;
#else
  const char *const url = req.url;
  const char *const method = req.method ? req.method : "GET";

  if (!ensure_curl()) {
    return SyncStatus::Unavailable;
  }

  CURL *curl = curl_easy_init();
  if (!curl) {
    return SyncStatus::Unavailable;
  }

  CurlXfer xfer;
  xfer.on_data = on_data ? &on_data : nullptr;
  xfer.on_progress = req.on_progress;
  xfer.progress_user = req.progress_user;
  xfer.should_cancel = req.should_cancel;
  xfer.cancel_user = req.cancel_user;
  xfer.max_body_bytes = req.max_body_bytes;

  curl_easy_setopt(curl, CURLOPT_URL, url);
  curl_easy_setopt(curl, CURLOPT_USERAGENT,
                   req.user_agent && req.user_agent[0] ? req.user_agent
                                                       : ANIKETOS_DIST_NAME);
  curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION,
                   req.follow_redirects ? 1L : 0L);
  curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 3L);
#if LIBCURL_VERSION_NUM >= 0x075500
  curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
#else
  curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, CURLPROTO_HTTPS);
#endif
  curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
  const size_t ca_bundle_size = static_cast<size_t>(
      reinterpret_cast<uintptr_t>(aniketos_curl_ca_bundle_end) -
      reinterpret_cast<uintptr_t>(aniketos_curl_ca_bundle_start));
  struct curl_blob ca_bundle {
    const_cast<unsigned char *>(aniketos_curl_ca_bundle_start), ca_bundle_size,
        CURL_BLOB_NOCOPY
  };
  curl_easy_setopt(curl, CURLOPT_CAINFO_BLOB, &ca_bundle);
  curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
  curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, aniketos_curl_write);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA, &xfer);
  if (req.on_progress || req.should_cancel) {
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, aniketos_curl_xferinfo);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &xfer);
  }
  const long connect_timeout_ms =
      req.timeout_ms > 0 && req.timeout_ms < 30000 ? req.timeout_ms : 30000L;
  curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, connect_timeout_ms);
  if (req.timeout_ms > 0) {
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, static_cast<long>(req.timeout_ms));
  }
  if (std::strcmp(method, "POST") == 0) {
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, req.body ? req.body : "");
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE,
                     static_cast<curl_off_t>(req.body_len));
  }
  struct curl_slist *headers = nullptr;
  if (req.content_type && req.content_type[0]) {
    std::string line = "Content-Type: ";
    line += req.content_type;
    headers = curl_slist_append(headers, line.c_str());
  }
  if (req.accept && req.accept[0]) {
    std::string line = "Accept: ";
    line += req.accept;
    headers = curl_slist_append(headers, line.c_str());
  }
  for (const char *const *line = req.headers; line && *line; ++line) {
    headers = curl_slist_append(headers, *line);
  }
  if (headers) {
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
  }

  const CURLcode rc = curl_easy_perform(curl);
  long http_code = 0;
  long ssl_verify = 0;
  curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
  if (rc == CURLE_PEER_FAILED_VERIFICATION) {
    curl_easy_getinfo(curl, CURLINFO_SSL_VERIFYRESULT, &ssl_verify);
  }
  if (req.status_out) {
    *req.status_out = http_code;
  }
  if (req.retry_after_out) {
    curl_off_t retry_after = 0;
    curl_easy_getinfo(curl, CURLINFO_RETRY_AFTER, &retry_after);
    *req.retry_after_out = static_cast<long>(retry_after);
  }

  if (headers) {
    curl_slist_free_all(headers);
  }
  curl_easy_cleanup(curl);

  if (xfer.st != SyncStatus::Ok) {
    return xfer.st;
  }
  if (rc != CURLE_OK) {
    if (rc == CURLE_PEER_FAILED_VERIFICATION) {
      if (ssl_verify == kX509CertNotYetValid ||
          ssl_verify == kX509CertHasExpired) {
        return SyncStatus::Clock;
      }
      return SyncStatus::Tls;
    }
    return SyncStatus::Network;
  }
  const int min_code = req.status_min > 0 ? req.status_min : 200;
  const int max_code = req.status_max > 0 ? req.status_max : 299;
  if (http_code < min_code || http_code > max_code) {
    if (http_code == 404 || http_code == 410) {
      return SyncStatus::NotFound;
    }
    return SyncStatus::Network;
  }
  return SyncStatus::Ok;
#endif
}

}
