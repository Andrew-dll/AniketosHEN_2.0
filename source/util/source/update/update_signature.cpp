#include "update/update_signature.hpp"

#include <aniketos/update_files.h>
#include <aniketos/update_key.h>

#include <openssl/evp.h>

#include <cstddef>
#include <cstdio>

namespace aniketos::update {

namespace {

constexpr int kPublicKeySize = 32;
constexpr std::size_t kSignatureBase64Size = 88;
constexpr int kSignatureSize = 64;
constexpr int kDecodedSignatureSize = 66;

}

std::string signed_message(std::string_view version, std::uint64_t size,
                           std::string_view sha256) {
  char text[160];
  const std::string version_text(version);
  const std::string sha_text(sha256);
  const int length = std::snprintf(
      text, sizeof(text), ANIKETOS_UPDATE_SIGNED_FORMAT, version_text.c_str(),
      static_cast<unsigned long long>(size), sha_text.c_str());
  return length > 0 && static_cast<std::size_t>(length) < sizeof(text)
             ? std::string(text)
             : std::string{};
}

bool signature_valid(const std::uint8_t pubkey[32], const Manifest &manifest) {
  if (pubkey == nullptr) {
    return false;
  }
  std::uint8_t key_bits = 0;
  for (int i = 0; i < kPublicKeySize; ++i) {
    key_bits |= pubkey[i];
  }
  if (key_bits == 0 || manifest.sig.size() != kSignatureBase64Size ||
      manifest.sig[86] != '=' || manifest.sig[87] != '=') {
    return false;
  }

  unsigned char decoded[kDecodedSignatureSize];
  if (EVP_DecodeBlock(
          decoded,
          reinterpret_cast<const unsigned char *>(manifest.sig.data()),
          static_cast<int>(kSignatureBase64Size)) != kDecodedSignatureSize) {
    return false;
  }
  unsigned char reencoded[kSignatureBase64Size + 1];
  if (EVP_EncodeBlock(reencoded, decoded, kSignatureSize) !=
          static_cast<int>(kSignatureBase64Size) ||
      std::string_view(reinterpret_cast<const char *>(reencoded),
                       kSignatureBase64Size) != manifest.sig) {
    return false;
  }

  const std::string message =
      signed_message(manifest.version, manifest.size, manifest.sha256);
  if (message.empty()) {
    return false;
  }

  EVP_PKEY *key =
      EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr, pubkey,
                                  kPublicKeySize);
  EVP_MD_CTX *ctx = EVP_MD_CTX_new();
  const bool ok =
      key != nullptr && ctx != nullptr &&
      EVP_DigestVerifyInit(ctx, nullptr, nullptr, nullptr, key) == 1 &&
      EVP_DigestVerify(ctx, decoded, kSignatureSize,
                       reinterpret_cast<const unsigned char *>(message.data()),
                       message.size()) == 1;
  EVP_MD_CTX_free(ctx);
  EVP_PKEY_free(key);
  return ok;
}

bool release_signature_valid(const Manifest &manifest) {
  std::uint8_t key[kPublicKeySize];
  return aniketos_update_parse_pubkey(ANIKETOS_UPDATE_PUBKEY_HEX, key) &&
         signature_valid(key, manifest);
}

}
