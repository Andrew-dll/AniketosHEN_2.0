#include "cheats/i_cheat_parser.hpp"

#include <cstdlib>
#include <cstring>

#include "cheats/cheat_engine_internal.h"

extern "C" {
#include "mc4/aes.h"
#include "mc4/base64.h"
}

namespace aniketos::cheats {

int parseXmlBuffer(char *xml, aniketos_cheat_file_t &out);

namespace {

const uint8_t kMc4AesKey[] = "304c6528f659c766110239a51cl5dd9c";
const uint8_t kMc4AesIv[] = "u@}kzW2u[u(8DWar";

void wipeAndFree(void *buffer, size_t size) {
  aniketos_cheat_secure_zero(buffer, size);
  std::free(buffer);
}

char *decryptMc4Payload(const char *encoded, size_t encoded_size,
                        size_t *plaintext_size) {
  size_t decoded_size = 0;
  unsigned char *decoded = base64_decode(
      reinterpret_cast<const unsigned char *>(encoded), encoded_size,
      &decoded_size);
  if (decoded == nullptr) {
    return nullptr;
  }
  if (decoded_size == 0 || decoded_size % 16 != 0) {
    wipeAndFree(decoded, decoded_size);
    return nullptr;
  }

  auto *plaintext = static_cast<uint8_t *>(std::calloc(decoded_size + 1, 1));
  if (plaintext == nullptr) {
    wipeAndFree(decoded, decoded_size);
    return nullptr;
  }

  std::memcpy(plaintext, decoded, decoded_size);
  wipeAndFree(decoded, decoded_size);

  struct AES_ctx ctx {};
  AES_init_ctx_iv(&ctx, kMc4AesKey, kMc4AesIv);
  AES_CBC_decrypt_buffer(&ctx, plaintext, decoded_size);
  aniketos_cheat_secure_zero(&ctx, sizeof(ctx));
  plaintext[decoded_size] = '\0';
  *plaintext_size = decoded_size;
  return reinterpret_cast<char *>(plaintext);
}

}

class Mc4CheatParser final : public ICheatParser {
public:
  const char *name() const override { return "mc4"; }

  int parse(const uint8_t *data, size_t size,
            aniketos_cheat_file_t &out) override {
    if (data == nullptr || size == 0) {
      return -1;
    }
    size_t plaintext_size = 0;
    char *plaintext = decryptMc4Payload(
        reinterpret_cast<const char *>(data), size, &plaintext_size);
    if (plaintext == nullptr) {
      return -1;
    }
    const int result = parseXmlBuffer(plaintext, out);
    wipeAndFree(plaintext, plaintext_size);
    return result;
  }
};

std::unique_ptr<ICheatParser> makeMc4CheatParser() {
  return std::make_unique<Mc4CheatParser>();
}

}
