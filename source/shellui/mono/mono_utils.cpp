/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "hooked_funcs.hpp"
#include "external_symbols.hpp"

#include <cctype>
#include <cstdint>
#include <cstring>
#include <pthread.h>
#include <string>
#include <vector>

std::vector<unsigned char> encrypt_decrypt(const unsigned char *data,
                                           size_t size,
                                           const std::string &key) {
  if (key.empty() || (!data && size != 0))
    return {};
  std::vector<unsigned char> result(size);
  const size_t key_length = key.size();
  for (size_t i = 0; i < size; ++i)
    result[i] = data[i] ^ key[i % key_length];
  return result;
}

static inline bool is_base64(unsigned char c) {
  return std::isalnum(c) != 0 || c == '+' || c == '/';
}

std::string base64_decode(const std::string &encoded_string) {
  const auto decode_value = [](unsigned char c) {
    return static_cast<unsigned char>(
        base64_chars.find(static_cast<char>(c)));
  };
  std::string decoded;
  unsigned char quartet[4] = {};
  unsigned char triple[3] = {};
  size_t quartet_length = 0;

  for (char raw : encoded_string) {
    const unsigned char c = static_cast<unsigned char>(raw);
    if (c == '=' || !is_base64(c))
      break;
    quartet[quartet_length++] = c;
    if (quartet_length == 4) {
      for (unsigned char &value : quartet)
        value = decode_value(value);
      triple[0] = static_cast<unsigned char>((quartet[0] << 2) +
                                             ((quartet[1] & 0x30) >> 4));
      triple[1] = static_cast<unsigned char>(((quartet[1] & 0x0f) << 4) +
                                             ((quartet[2] & 0x3c) >> 2));
      triple[2] = static_cast<unsigned char>(((quartet[2] & 0x03) << 6) +
                                             quartet[3]);
      decoded.append(reinterpret_cast<const char *>(triple), 3);
      quartet_length = 0;
    }
  }

  if (quartet_length > 0) {
    for (size_t i = quartet_length; i < 4; ++i)
      quartet[i] = 0;
    for (unsigned char &value : quartet)
      value = decode_value(value);
    triple[0] = static_cast<unsigned char>((quartet[0] << 2) +
                                           ((quartet[1] & 0x30) >> 4));
    triple[1] = static_cast<unsigned char>(((quartet[1] & 0x0f) << 4) +
                                           ((quartet[2] & 0x3c) >> 2));
    triple[2] = static_cast<unsigned char>(((quartet[2] & 0x03) << 6) +
                                           quartet[3]);
    decoded.append(reinterpret_cast<const char *>(triple),
                   quartet_length - 1);
  }

  return decoded;
}

int find_and_replace(unsigned char *buffer, int buffer_size,
                     const char *target, const char *replacement) {
  if (!buffer || !target || !replacement || buffer_size < 0)
    return 0;
  const size_t target_length = strlen(target);
  const size_t replacement_length = strlen(replacement);
  if (target_length == 0 ||
      static_cast<size_t>(buffer_size) < target_length)
    return 0;

  const size_t size = static_cast<size_t>(buffer_size);
  unsigned char *found = nullptr;
  for (size_t i = 0; i + target_length <= size; ++i) {
    if (memcmp(buffer + i, target, target_length) == 0) {
      found = buffer + i;
      break;
    }
  }
  if (!found)
    return 0;

  if (replacement_length == target_length) {
    memcpy(found, replacement, replacement_length);
    return 1;
  }

  const size_t offset = static_cast<size_t>(found - buffer);
  const size_t bytes_after = size - offset - target_length;
  if (replacement_length < target_length) {
    memcpy(found, replacement, replacement_length);
    memmove(found + replacement_length, found + target_length, bytes_after);
  } else {
    memmove(found + replacement_length, found + target_length, bytes_after);
    memcpy(found, replacement, replacement_length);
  }
  return 1;
}

int replace_all(unsigned char *buffer, int *buffer_size, int buffer_capacity,
                const char *target, const char *replacement) {
  if (!buffer || !buffer_size || !target || !replacement ||
      buffer_capacity < 0 || *buffer_size < 0)
    return 0;
  const size_t target_length = strlen(target);
  const size_t replacement_length = strlen(replacement);
  if (target_length == 0)
    return 0;

  size_t size = static_cast<size_t>(*buffer_size);
  const size_t capacity = static_cast<size_t>(buffer_capacity);
  if (size > capacity)
    return 0;
  int count = 0;
  size_t i = 0;
  while (i + target_length <= size) {
    if (memcmp(buffer + i, target, target_length) != 0) {
      ++i;
      continue;
    }
    const size_t new_size = size + replacement_length - target_length;
    if (new_size > capacity)
      return count;
    if (replacement_length != target_length) {
      memmove(buffer + i + replacement_length, buffer + i + target_length,
              size - i - target_length);
      size = new_size;
      *buffer_size = static_cast<int>(new_size);
    }
    memcpy(buffer + i, replacement, replacement_length);
    i += replacement_length;
    ++count;
  }
  return count;
}

int ItemzLaunchByUri(const char *uri) {
  if (!uri || !sceShellUIUtilInitialize || !sceShellUIUtilLaunchByUri)
    return -1;

  SceShellUIUtilLaunchByUriParam param{};
  param.size = sizeof(SceShellUIUtilLaunchByUriParam);
  sceShellUIUtilInitialize();
  int user_id = -1;
  if (sceUserServiceGetForegroundUser(&user_id) == 0)
    param.userId = static_cast<uint32_t>(user_id);
  return sceShellUIUtilLaunchByUri(uri, &param);
}

void GoToHome() {
  ItemzLaunchByUri("pshomeui:navigateToHome?bootCondition=psButton");
}

struct URIThreadData {
  std::string uri;
};

void *GoToURIThread(void *arg) {
  URIThreadData *data = static_cast<URIThreadData *>(arg);
  ItemzLaunchByUri(data->uri.c_str());
  delete data;
  return nullptr;
}

void GoToURI(const char *uri) {
  if (!uri)
    return;
  URIThreadData *data = new URIThreadData{std::string(uri)};
  pthread_t thread;
  if (pthread_create(&thread, nullptr, GoToURIThread, data) != 0) {
    delete data;
    return;
  }
  pthread_detach(thread);
}
