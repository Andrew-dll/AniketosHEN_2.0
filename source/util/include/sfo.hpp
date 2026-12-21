/* Copyright (C) 2025 OnionHEN / LightningMods

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 3, or (at your option) any
later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; see the file COPYING. If not, see
<http://www.gnu.org/licenses/>.  */

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <type_traits>
#include <vector>

using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using s8 = std::int8_t;
using s16 = std::int16_t;
using s32 = std::int32_t;
using s64 = std::int64_t;
using unat = std::uintptr_t;

struct SfoHeader {
  u32 magic;
  u32 version;
  u32 keyTabOffs;
  u32 dataTabOffs;
  u32 entryCount;
};

struct SfoEntry {
  u16 keyOffs;
  u16 paramFmt;
  u32 paramLen;
  u32 paramMax;
  u32 dataOffs;
};

enum FmtParam : u16 {
  Fmt_StrS = 0x004,
  Fmt_Utf8 = 0x204,
  Fmt_SInt32 = 0x404,
  Fmt_Invalid = 0x000
};

class SfoReader {
  u64 size_ = 0;
  const u8 *data_ = nullptr;
  SfoHeader *header_ = nullptr;
  SfoEntry *entries_ = nullptr;

  static bool isNum(const SfoEntry *e) {
    return e && e->paramFmt == Fmt_SInt32;
  }

  static bool isText(const SfoEntry *e) {
    return e && (e->paramFmt == Fmt_StrS || e->paramFmt == Fmt_Utf8);
  }

  static std::string decodeString(const std::vector<u8> &bytes) {
    if (bytes.empty())
      return {};
    std::size_t length = 0;
    while (length < bytes.size() && bytes[length] != 0)
      ++length;
    return std::string(reinterpret_cast<const char *>(bytes.data()), length);
  }

  template<typename E>
  using EnableIfEntry = std::enable_if_t<
      std::is_same_v<E, SfoEntry *> || std::is_same_v<E, std::nullptr_t>, int>;

  u32 getValue(SfoEntry *e, u32 defVal, bool *res) {
    if (res)
      *res = false;
    u32 value = defVal;
    if (e && isNum(e)) {
      std::vector<u8> entryData;
      if (getEntryData(e, entryData) && entryData.size() >= sizeof(value)) {
        std::memcpy(&value, entryData.data(), sizeof(value));
        if (res)
          *res = true;
      }
    }
    return value;
  }

public:
  void setData(const u8 *sfoData = nullptr, const u64 sfoSize = 0) {
    data_ = sfoData;
    size_ = sfoData ? sfoSize : 0;
    header_ = nullptr;
    entries_ = nullptr;
    if (!data_ || size_ < sizeof(SfoHeader))
      return;
    const auto *header = reinterpret_cast<const SfoHeader *>(data_);
    const u64 entriesEnd =
        sizeof(SfoHeader) +
        static_cast<u64>(header->entryCount) * sizeof(SfoEntry);
    if (header->magic != 0x46535000u || header->version != 0x00000101u ||
        entriesEnd > size_ || static_cast<u64>(header->keyTabOffs) < entriesEnd ||
        static_cast<u64>(header->keyTabOffs) > size_ ||
        static_cast<u64>(header->dataTabOffs) < header->keyTabOffs ||
        static_cast<u64>(header->dataTabOffs) > size_)
      return;
    header_ = const_cast<SfoHeader *>(header);
    entries_ = reinterpret_cast<SfoEntry *>(
        const_cast<u8 *>(data_ + sizeof(SfoHeader)));
  }

  SfoReader(const u8 *sfoData = nullptr, const u64 sfoSize = 0) {
    setData(sfoData, sfoSize);
  }

  SfoReader(const std::vector<u8> &sfoData) {
    setData(sfoData.data(), sfoData.size());
  }

  template<typename T = u32>
  inline T operator[](SfoEntry *e) {
    if constexpr (std::is_same_v<T, std::string>) {
      std::string value;
      std::vector<u8> entryData;
      if (isText(e) && getEntryData(e, entryData))
        value = decodeString(entryData);
      return value;
    } else {
      T value{};
      std::vector<u8> entryData;
      if (isNum(e) && getEntryData(e, entryData) &&
          entryData.size() >= sizeof(T))
        std::memcpy(&value, entryData.data(), sizeof(T));
      return value;
    }
  }

  inline SfoEntry *_ent(u32 index) {
    if (!header_ || !entries_ || index >= header_->entryCount)
      return nullptr;
    const u64 offset =
        sizeof(SfoHeader) + static_cast<u64>(sizeof(SfoEntry)) * index;
    if (offset + sizeof(SfoEntry) > size_)
      return nullptr;
    return &entries_[index];
  }

  template<typename T>
  T GetValueFor(const std::string key) {
    for (u32 i = 0;; ++i) {
      SfoEntry *e = _ent(i);
      if (!e)
        break;
      std::string k;
      if (getEntryKey(e, k) && k == key) {
        if constexpr (std::is_same_v<T, std::string>) {
          return GetString(e);
        } else if constexpr (std::is_same_v<T, u64>) {
          bool ok = false;
          const u32 value = getValue(e, 0, &ok);
          return ok ? static_cast<u64>(value) : ~u64{0};
        } else {
          return static_cast<T>(getValue(e, 0, nullptr));
        }
      }
    }
    if constexpr (std::is_same_v<T, u64>)
      return ~u64{0};
    else
      return T();
  }

  inline bool getEntryKey(SfoEntry *e, std::string &keyStr) {
    if (!header_ || !data_ || !e)
      return false;
    const u64 offset = static_cast<u64>(header_->keyTabOffs) + e->keyOffs;
    if (offset >= size_)
      return false;
    const char *key = reinterpret_cast<const char *>(data_ + offset);
    const std::size_t maxLength = static_cast<std::size_t>(size_ - offset);
    const void *end = std::memchr(key, '\0', maxLength);
    if (!end)
      return false;
    keyStr.assign(key, static_cast<const char *>(end));
    return true;
  }

  inline bool getEntryKey(u32 index, std::string &keyStr) {
    SfoEntry *e = _ent(index);
    return e && getEntryKey(e, keyStr);
  }

  inline bool getEntryData(SfoEntry *e, std::vector<u8> &entData) {
    entData.clear();
    if (!header_ || !data_ || !e)
      return false;
    const u64 offset = static_cast<u64>(header_->dataTabOffs) + e->dataOffs;
    if (offset > size_ || e->paramLen > size_ - offset)
      return false;
    entData.resize(e->paramLen);
    if (e->paramLen > 0)
      std::memcpy(entData.data(), data_ + offset, e->paramLen);
    return true;
  }

  inline bool getEntryData(u32 index, std::vector<u8> &entData) {
    SfoEntry *e = _ent(index);
    return e && getEntryData(e, entData);
  }

  std::string GetKey(SfoEntry *e, std::string defVal = std::string()) {
    std::string key(defVal);
    getEntryKey(e, key);
    return key;
  }

  template<typename E = SfoEntry *, EnableIfEntry<E> = 0>
  std::string GetString(E e, std::string defVal = std::string(),
                        bool *res = nullptr) {
    if (res)
      *res = false;
    std::string value(defVal);
    SfoEntry *entry = e;
    if (entry && isText(entry)) {
      std::vector<u8> entryData;
      if (getEntryData(entry, entryData)) {
        value = decodeString(entryData);
        if (res)
          *res = true;
      }
    }
    return value;
  }

  std::string GetString(u32 index, std::string defVal = std::string(),
                        bool *res = nullptr) {
    return GetString(_ent(index), defVal, res);
  }

  template<typename T = u32, typename E = SfoEntry *,
           EnableIfEntry<E> = 0>
  inline T GetValue(E e, T defVal = ~0, bool *res = nullptr) {
    bool ok = false;
    SfoEntry *entry = e;
    const u32 value = getValue(entry, 0, &ok);
    if (res)
      *res = ok;
    return ok ? static_cast<T>(value) : defVal;
  }

  template<typename T = u32, typename I = u32,
           std::enable_if_t<std::is_integral_v<I>, int> = 0>
  inline T GetValue(I index, T defVal = ~0, bool *res = nullptr) {
    bool ok = false;
    const u32 value =
        getValue(_ent(static_cast<u32>(index)), 0, &ok);
    if (res)
      *res = ok;
    return ok ? static_cast<T>(value) : defVal;
  }
};
