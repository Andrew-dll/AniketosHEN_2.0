#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

extern "C" {
#include "sha256.h"
}

namespace PinLockCore {

constexpr int64_t kIdleSeconds = 10 * 60;
constexpr int64_t kRestGapSeconds = 60;

inline bool ValidPin(const std::string &pin) {
  if (pin.size() < 4 || pin.size() > 8)
    return false;
  for (const char digit : pin) {
    if (digit < '0' || digit > '9')
      return false;
  }
  return true;
}

inline std::string Hex(const uint8_t *bytes, size_t count) {
  constexpr char kHexDigits[] = "0123456789abcdef";
  std::string out(count * 2, '\0');
  for (size_t i = 0; i < count; ++i) {
    out[2 * i] = kHexDigits[bytes[i] >> 4];
    out[2 * i + 1] = kHexDigits[bytes[i] & 0x0f];
  }
  return out;
}

inline std::string Sha256Hex(const std::string &text) {
  SHA256_CTX context;
  uint8_t digest[SHA256_BLOCK_SIZE] = {};
  sha256_init(&context);
  sha256_update(&context, reinterpret_cast<const uint8_t *>(text.data()),
                text.size());
  sha256_final(&context, digest);
  return Hex(digest, sizeof(digest));
}

inline std::string MakeRecord(const std::string &salt,
                              const std::string &pin) {
  return "v1 " + salt + " " + Sha256Hex(salt + ":" + pin) + "\n";
}

inline bool Matches(const std::string &record, const std::string &pin) {
  char salt[65] = {};
  char hash[65] = {};
  int parsed = 0;
  if (record.compare(0, 3, "v1 ") != 0)
    return false;
  if (std::sscanf(record.c_str(), "v1 %64s %64s%n", salt, hash, &parsed) != 2)
    return false;
  if (record.find_first_not_of(" \t\r\n", static_cast<size_t>(parsed)) !=
      std::string::npos)
    return false;
  return Sha256Hex(std::string(salt) + ":" + pin) == hash;
}

struct Session {
  bool unlocked = false;
  int64_t last_use = 0;
  int user = -1;
};

inline bool StillOpen(const Session &session, int64_t now, int user) {
  return session.unlocked && session.user == user && now >= session.last_use &&
         now - session.last_use <= kIdleSeconds;
}

}
