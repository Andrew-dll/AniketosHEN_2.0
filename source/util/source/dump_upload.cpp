/* Copyright (C) 2026 OnionHEN / LightningMods */

#include "dump_upload.hpp"

#include "cheats/sync/http_transport_ps5.hpp"
#include "util_platform.h"

#include <aniketos/distribution.h>
#include <aniketos/notify.h>
#include <aniketos/version.h>
#include <onion_cjson.hpp>

#include <openssl/sha.h>
#include <zlib.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <pthread.h>
#include <set>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#ifndef ANIKETOS_REPORT_URL
#define ANIKETOS_REPORT_URL ""
#endif

namespace {

using namespace aniketos::dump_upload;
using aniketos::cheats::sync::HttpRequest;
using aniketos::cheats::sync::Ps5HttpTransport;
using aniketos::cheats::sync::SyncStatus;

constexpr const char *kRoot = ANIKETOS_DIST_DATA_ROOT "/dumps/rnps";
constexpr const char *kSentPath = ANIKETOS_DIST_DATA_ROOT "/dumps/sent.txt";
constexpr const char *kDiagReportPath =
    ANIKETOS_DIST_DATA_ROOT "/x5guard_diag.json";
constexpr size_t kMaxFilesPerRun = 60;
constexpr long kMaxRetryWaitSeconds = 120;
constexpr long kDefaultRetryWaitSeconds = 30;
constexpr size_t kIoBufferSize = 64 * 1024;
constexpr size_t kMaxIndexBytes = 4 * 1024 * 1024;
constexpr size_t kMaxDiagBytes = 4 * 1024 * 1024;
constexpr size_t kMaxSentBytes = 1024 * 1024;
constexpr int kIoTimeoutMs = 120000;
constexpr size_t kMaxReplyBytes = 2 * 1024 * 1024;

std::atomic<bool> running{false};

std::string read_file_text(const char *path, size_t max_bytes) {
  char *buffer = nullptr;
  size_t size = 0;
  if (util_file_read_alloc(path, &buffer, &size, max_bytes) != 0 || !buffer)
    return {};
  std::string text(buffer, size);
  std::free(buffer);
  return text;
}

std::string to_hex(const unsigned char *digest, size_t size) {
  static constexpr char kHexDigits[] = "0123456789abcdef";
  std::string out(size * 2, '\0');
  for (size_t i = 0; i < size; ++i) {
    out[i * 2] = kHexDigits[digest[i] >> 4];
    out[i * 2 + 1] = kHexDigits[digest[i] & 0x0f];
  }
  return out;
}

bool digest_and_compress(const std::string &path, std::string *sha1,
                         std::string *gz) {
  FILE *file = std::fopen(path.c_str(), "rb");
  if (!file)
    return false;

  SHA_CTX sha;
  SHA1_Init(&sha);

  const bool compress = gz != nullptr;
  z_stream stream{};
  if (compress &&
      deflateInit2(&stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED, 15 + 16, 8,
                   Z_DEFAULT_STRATEGY) != Z_OK) {
    std::fclose(file);
    return false;
  }

  std::vector<unsigned char> input(kIoBufferSize);
  std::vector<unsigned char> output(kIoBufferSize);
  bool ok = true;
  int flush = Z_NO_FLUSH;
  do {
    const size_t got = std::fread(input.data(), 1, input.size(), file);
    if (got < input.size()) {
      ok = !std::ferror(file);
      flush = Z_FINISH;
    }
    SHA1_Update(&sha, input.data(), got);
    if (!compress || !ok)
      continue;

    stream.next_in = input.data();
    stream.avail_in = static_cast<uInt>(got);
    for (;;) {
      stream.next_out = output.data();
      stream.avail_out = static_cast<uInt>(output.size());
      const int status = deflate(&stream, flush);
      if (status != Z_OK && status != Z_STREAM_END) {
        ok = false;
        break;
      }
      gz->append(reinterpret_cast<const char *>(output.data()),
                 output.size() - stream.avail_out);
      if (status == Z_STREAM_END)
        break;
      if (flush == Z_FINISH)
        continue;
      if (stream.avail_out != 0 || stream.avail_in == 0)
        break;
    }
  } while (ok && flush != Z_FINISH);

  if (compress)
    deflateEnd(&stream);
  std::fclose(file);
  if (!ok)
    return false;

  unsigned char digest[SHA_DIGEST_LENGTH];
  SHA1_Final(digest, &sha);
  *sha1 = to_hex(digest, sizeof(digest));
  return true;
}

long long regular_file_size(const std::string &path) {
  struct stat st {};
  return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode)
             ? static_cast<long long>(st.st_size)
             : -1;
}

void record_sent(const std::string &sha1) {
  FILE *file = std::fopen(kSentPath, "a");
  if (!file)
    return;
  std::fprintf(file, "%s\n", sha1.c_str());
  std::fclose(file);
}

std::string url_host(const char *url) {
  const char *scheme = std::strstr(url, "://");
  if (!scheme)
    return {};
  const char *host = scheme + 3;
  return std::string(host, std::strcspn(host, ":/?#"));
}

struct Relay {
  std::string base;
  std::string host;
  std::string model;
  Ps5HttpTransport http;
  bool waited = false;

  long request(const std::string &url, const char *method,
               const std::string &body,
               const std::vector<std::string> &extra, std::string *reply) {
    for (;;) {
      std::vector<const char *> lines;
      lines.reserve(extra.size() + 2);
      for (const std::string &line : extra)
        lines.push_back(line.c_str());
      lines.push_back("Expect:");
      lines.push_back(nullptr);

      HttpRequest req;
      req.url = url.c_str();
      req.method = method;
      req.content_type = body.empty() ? nullptr : "application/gzip";
      req.accept = "application/json";
      req.user_agent = ANIKETOS_DIST_NAME "/" ANIKETOSHEN_VERSION;
      req.host_allow = host.c_str();
      req.body = body.data();
      req.body_len = body.size();
      req.timeout_ms = kIoTimeoutMs;
      req.status_min = 200;
      req.status_max = 599;
      req.max_body_bytes = kMaxReplyBytes;
      req.headers = lines.data();

      long status = 0;
      long retry_after = 0;
      req.status_out = &status;
      req.retry_after_out = &retry_after;
      reply->clear();
      const SyncStatus result = http.perform(
          req, [reply](const void *data, size_t size) {
            reply->append(static_cast<const char *>(data), size);
            return SyncStatus::Ok;
          });
      if (result != SyncStatus::Ok)
        return 0;
      if ((status != 429 && status != 503) || waited)
        return status;
      waited = true;
      const long wait_seconds =
          std::min(retry_after > 0 ? retry_after : kDefaultRetryWaitSeconds,
                   kMaxRetryWaitSeconds);
      sleep(static_cast<unsigned>(wait_seconds));
    }
  }
};

enum class Stop { None, Busy, Full, Failed };

void *upload_thread(void *) {
  Relay relay;
  relay.base = RelayBase(ANIKETOS_REPORT_URL);
  relay.host = url_host(ANIKETOS_REPORT_URL);
  onion_cjson::Root diag(read_file_text(kDiagReportPath, kMaxDiagBytes));
  relay.model = HeaderValue(onion_cjson::string_item(diag.get(), "model", ""));

  std::set<std::string> sent =
      ParseSentList(read_file_text(kSentPath, kMaxSentBytes));
  std::vector<std::string> firmwares;
  if (DIR *dir = opendir(kRoot)) {
    while (dirent *entry = readdir(dir)) {
      if (IsFirmwareName(entry->d_name))
        firmwares.emplace_back(entry->d_name);
    }
    closedir(dir);
  }
  std::sort(firmwares.begin(), firmwares.end());

  int local = 0;
  int uploaded = 0;
  int already = 0;
  size_t tried = 0;
  std::string complete;
  bool left_over = false;
  Stop stop = Stop::None;

  for (const std::string &firmware : firmwares) {
    if (stop != Stop::None)
      break;
    const std::string folder = std::string(kRoot) + "/" + firmware;
    std::vector<Entry> entries = ParseIndex(
        read_file_text((folder + "/index.txt").c_str(), kMaxIndexBytes));
    std::vector<Entry> present;
    std::set<std::string> unique;
    for (Entry &entry : entries) {
      const std::string path = folder + "/" + entry.file;
      const long long size = regular_file_size(path);
      if (size < 0 || (entry.size >= 0 && size != entry.size))
        continue;
      if (entry.sha1.empty() &&
          !digest_and_compress(path, &entry.sha1, nullptr))
        continue;
      if (unique.insert(entry.sha1).second)
        present.push_back(entry);
    }
    if (present.empty())
      continue;
    local += static_cast<int>(present.size());
    const std::set<std::string> none;
    if (ToSend(present, none, sent, present.size()).empty()) {
      already += static_cast<int>(present.size());
      continue;
    }

    if (tried >= kMaxFilesPerRun) {
      left_over = true;
      break;
    }
    std::string reply;
    const long status = relay.request(
        relay.base + "/aniketoshen/dumps/have?firmware=" + firmware, "GET", "",
        {}, &reply);
    if (status == 429 || status == 503) {
      stop = Stop::Busy;
      break;
    }
    const Have have = status == 200 ? ParseHave(reply) : Have{};
    if (status != 200 || !have.ok) {
      stop = Stop::Failed;
      break;
    }
    if (have.complete) {
      already += static_cast<int>(present.size());
      complete += (complete.empty() ? "" : ", ") + firmware;
      continue;
    }
    const size_t room = kMaxFilesPerRun - tried;
    const std::vector<size_t> plan =
        ToSend(present, have.sha1s, sent, room);
    const size_t wanted =
        ToSend(present, have.sha1s, sent, present.size()).size();
    already += static_cast<int>(present.size() - wanted);
    left_over = left_over || wanted > plan.size();

    for (size_t index : plan) {
      const Entry &entry = present[index];
      const std::string path = folder + "/" + entry.file;
      std::string sha1;
      std::string gz;
      if (!digest_and_compress(path, &sha1, &gz) || sha1 != entry.sha1)
        continue;
      if (have.max_gz_bytes > 0 &&
          static_cast<unsigned long long>(gz.size()) >
              static_cast<unsigned long long>(have.max_gz_bytes))
        continue;
      const std::vector<std::string> headers = {
          "X-Aniketos-Dump: 1",
          "X-Firmware: " + HeaderValue(firmware),
          "X-Model: " + relay.model,
          "X-Hen-Version: " + HeaderValue(ANIKETOSHEN_VERSION),
          "X-App: " + HeaderValue(entry.app),
          "X-Title-Id: " + HeaderValue(entry.title_id),
          "X-App-Version: " + HeaderValue(entry.version),
          "X-Sha1: " + sha1};
      ++tried;
      const long code = relay.request(relay.base + "/aniketoshen/dump", "POST",
                                      gz, headers, &reply);
      const std::string stored = code == 200 ? ParseStored(reply) : "";
      if (stored == "new" || stored == "duplicate") {
        record_sent(sha1);
        sent.insert(sha1);
        if (stored == "new")
          ++uploaded;
        else
          ++already;
        continue;
      }
      if (stored == "complete") {
        complete += (complete.empty() ? "" : ", ") + firmware;
        break;
      }
      if (code == 400)
        continue;
      stop = code == 507                 ? Stop::Full
             : code == 429 || code == 503 ? Stop::Busy
                                          : Stop::Failed;
      break;
    }
  }

  if (uploaded > 0 && (stop != Stop::None || left_over))
    aniketos_notify(true, "notify.x5guard.dumps.sent_more_fmt", uploaded);
  else if (uploaded > 0)
    aniketos_notify(true, "notify.x5guard.dumps.sent_fmt", uploaded, already);
  else if (stop == Stop::Busy)
    aniketos_notify(true, "notify.x5guard.dumps.busy");
  else if (stop == Stop::Full)
    aniketos_notify(true, "notify.x5guard.dumps.full");
  else if (stop == Stop::Failed)
    aniketos_notify(true, "notify.x5guard.dumps.failed");
  else if (local == 0)
    aniketos_notify(true, "notify.x5guard.dumps.none");
  else if (left_over)
    aniketos_notify(true, "notify.x5guard.dumps.sent_more_fmt", 0);
  else if (!complete.empty())
    aniketos_notify(true, "notify.x5guard.dumps.complete_fmt", complete.c_str());
  else
    aniketos_notify(true, "notify.x5guard.dumps.had_all_fmt", already);
  running = false;
  return nullptr;
}

}

const char *dump_upload_start() {
  if (!ANIKETOS_REPORT_URL[0] || RelayBase(ANIKETOS_REPORT_URL).empty())
    return "off";
  if (running.exchange(true))
    return "busy";
  pthread_attr_t attr;
  if (pthread_attr_init(&attr) != 0) {
    running = false;
    return "failed";
  }
  const int state =
      pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  pthread_t thread = nullptr;
  const bool created =
      state == 0 && pthread_create(&thread, &attr, upload_thread, nullptr) == 0;
  pthread_attr_destroy(&attr);
  if (!created) {
    running = false;
    return "failed";
  }
  return "queued";
}
