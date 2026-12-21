#pragma once

#include <cstddef>
#include <set>
#include <string>
#include <vector>

namespace aniketos::dump_upload {

struct Entry {
  std::string file;
  std::string app;
  std::string title_id;
  std::string version;
  std::string sha1;
  long long size = -1;
};

bool ParseIndexLine(const std::string &line, Entry *out);
std::vector<Entry> ParseIndex(const std::string &text);

bool IsFirmwareName(const std::string &name);
bool IsSha1(const std::string &text);

std::string HeaderValue(const std::string &value);

std::string RelayBase(const std::string &report_url);

std::set<std::string> ParseSentList(const std::string &text);

struct Have {
  bool ok = false;
  bool complete = false;
  std::set<std::string> sha1s;
  long long max_gz_bytes = 0;
};

Have ParseHave(const std::string &json);

std::string ParseStored(const std::string &json);

std::vector<size_t> ToSend(const std::vector<Entry> &entries,
                           const std::set<std::string> &have,
                           const std::set<std::string> &sent, size_t cap);

}

const char *dump_upload_start();
