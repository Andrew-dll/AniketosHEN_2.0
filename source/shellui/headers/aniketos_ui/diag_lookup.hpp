#pragma once

#include "external_symbols.hpp"
#include "x5guard/diag.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

namespace AniketosUI::DiagLookup {

enum Tag : unsigned { kHit = 1, kMiss = 2 };

inline bool First(const void *owner, const char *name, int n, Tag tag,
                  const char *name2 = nullptr) {
  constexpr std::size_t kSlots = 4096;
  constexpr std::size_t kProbes = 16;
  constexpr uint64_t kFnvOffset = 1469598103934665603ull;
  constexpr uint64_t kFnvPrime = 1099511628211ull;
  static std::atomic<uint64_t> seen[kSlots];
  uint64_t hash = kFnvOffset ^ reinterpret_cast<uintptr_t>(owner);
  hash *= kFnvPrime;
  hash ^= (static_cast<uint64_t>(static_cast<uint32_t>(n)) << 8) | tag;
  hash *= kFnvPrime;
  const auto hash_text = [&hash](const char *text) {
    for (const char *p = text; p && *p; ++p) {
      hash ^= static_cast<unsigned char>(*p);
      hash *= kFnvPrime;
    }
    hash *= kFnvPrime;
  };
  hash_text(name);
  hash_text(name2);
  if (hash == 0)
    hash = 1;
  const std::size_t start = static_cast<std::size_t>(hash ^ (hash >> 29));
  for (std::size_t probe = 0; probe < kProbes; ++probe) {
    std::atomic<uint64_t> &slot = seen[(start + probe) & (kSlots - 1)];
    uint64_t current = slot.load(std::memory_order_relaxed);
    if (current == 0 &&
        slot.compare_exchange_strong(current, hash, std::memory_order_relaxed))
      return true;
    if (current == hash)
      return false;
  }
  return false;
}

inline std::string ClassName(MonoClass *klass) {
  if (!klass || !mono_class_get_name)
    return "?";
  const char *name = mono_class_get_name(klass);
  const char *space =
      mono_class_get_namespace ? mono_class_get_namespace(klass) : nullptr;
  std::string out =
      space && *space ? std::string(space) + "." : std::string();
  return out + (name ? name : "?");
}

inline std::string ImageName(MonoImage *image) {
  using ImageNameFn = const char *(*)(MonoImage *);
  static std::atomic<ImageNameFn> image_name{nullptr};
  ImageNameFn get_name = image_name.load(std::memory_order_relaxed);
  if (!get_name) {
    get_name =
        reinterpret_cast<ImageNameFn>(libmono_symbol("mono_image_get_name"));
    image_name.store(get_name, std::memory_order_relaxed);
  }
  if (!image || !get_name)
    return "?";
  const char *name = get_name(image);
  return name ? name : "?";
}

inline std::string ArgcsOf(MonoClass *klass, const char *name, bool parents) {
  std::string out;
  if (!name || !mono_class_get_methods || !mono_method_get_name ||
      !mono_method_signature || !mono_signature_get_param_count)
    return out;
  for (MonoClass *current = klass; current;
       current = parents && mono_class_get_parent
                     ? mono_class_get_parent(current)
                     : nullptr) {
    void *iter = nullptr;
    while (MonoMethod *method = mono_class_get_methods(current, &iter)) {
      const char *method_name = mono_method_get_name(method);
      MonoMethodSignature *sig = mono_method_signature(method);
      if (!method_name || !sig || std::strcmp(method_name, name) != 0)
        continue;
      if (!out.empty())
        out += ", ";
      out += std::to_string(mono_signature_get_param_count(sig));
    }
  }
  return out;
}

inline std::string What(const std::string &klass, const char *name, int argc) {
  std::string out = klass + "." + (name ? name : "?");
  return argc < 0 ? out : out + "/" + std::to_string(argc);
}

inline void NullTarget(X5Guard::Diag::Kind, const char *, int) {}

}

