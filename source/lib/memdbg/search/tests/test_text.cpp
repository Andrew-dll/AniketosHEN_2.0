#include "memdbg/fake_memory.hpp"
#include "memdbg/test.hpp"
#include "search/search.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace memdbg;

namespace {

constexpr size_t kPage = 16 * 1024;
constexpr Address kBase = 0x40000;

void write_bytes(std::vector<uint8_t> &bytes, size_t offset, std::string_view text) {
  std::copy(text.begin(), text.end(), bytes.begin() + offset);
}

void write_utf16(std::vector<uint8_t> &bytes, size_t offset, std::u16string_view text) {
  for (char16_t unit : text) {
    bytes[offset++] = static_cast<uint8_t>(unit);
    bytes[offset++] = static_cast<uint8_t>(unit >> 8);
  }
}

std::vector<Address> find_text(MemoryAccess &memory, std::string text, TextEncoding encoding,
                               bool case_sensitive, bool whole_string = false) {
  SearchControl control;
  SearchOptions options;
  options.chunk_size = kPage;
  const SearchResult result = search_text(
      memory, {std::move(text), encoding, case_sensitive, whole_string}, options, control);
  CHECK(result.error.empty());
  return result.hits;
}

std::vector<Address> at(std::initializer_list<size_t> offsets) {
  std::vector<Address> addresses;
  addresses.reserve(offsets.size());
  for (size_t offset : offsets) addresses.push_back(kBase + offset);
  return addresses;
}

void run() {
  FakeMemory memory;
  std::vector<uint8_t> bytes(3 * kPage, 0x01);
  write_bytes(bytes, 0, std::string_view("Gold\0", 5));
  write_bytes(bytes, 50, "xGold Coins");
  write_bytes(bytes, 100, std::string_view("\0gOLD\0", 6));
  write_bytes(bytes, 200, "G\xC3\xB6ld z\xC5\x82oto");
  write_bytes(bytes, kPage - 3, std::string_view("\0GOLD\0", 6));
  write_utf16(bytes, 1001, u"Gold");
  write_utf16(bytes, 2000, std::u16string_view(u"\0gold\0", 6));
  write_utf16(bytes, 2 * kPage - 5, u"GOLD");
  write_utf16(bytes, 3000, u"złoto \U0001F600");
  write_utf16(bytes, 3100, u"Ňold");
  memory.map(kBase, bytes);

  CHECK(find_text(memory, "Gold", TextEncoding::Utf8, true) == at({0, 51}));
  CHECK(find_text(memory, "gold", TextEncoding::Utf8, false) == at({0, 51, 101, kPage - 2}));
  CHECK(find_text(memory, "Gold", TextEncoding::Utf8, false, true) == at({0, 101, kPage - 2}));
  CHECK(find_text(memory, "Gold", TextEncoding::Utf8, true, true) == at({0}));
  CHECK(find_text(memory, "g\xC3\xB6LD Z\xC5\x82OTO", TextEncoding::Utf8, false) == at({200}));
  CHECK(find_text(memory, "G\xC3\x96ld", TextEncoding::Utf8, false).empty());

  CHECK(find_text(memory, "Gold", TextEncoding::Utf16LE, true) == at({1001}));
  CHECK(find_text(memory, "gold", TextEncoding::Utf16LE, false) ==
        at({1001, 2002, 2 * kPage - 5}));
  CHECK(find_text(memory, "GOLD", TextEncoding::Utf16LE, false, true) == at({2002}));
  CHECK(find_text(memory, "z\xC5\x82oto \xF0\x9F\x98\x80", TextEncoding::Utf16LE, true) ==
        at({3000}));
  CHECK(find_text(memory, "old", TextEncoding::Utf16LE, false).size() == 4);

  SearchControl control;
  CHECK(!search_text(memory, {"", TextEncoding::Utf8, true, false}, {}, control).error.empty());
  CHECK(!search_text(memory, {"\xC3", TextEncoding::Utf16LE, true, false}, {}, control)
             .error.empty());
  CHECK(!search_text(memory, {"\xC0\x80", TextEncoding::Utf8, true, false}, {}, control)
             .error.empty());
  SearchOptions capped;
  capped.max_hits = 2;
  const SearchResult cut =
      search_text(memory, {"o", TextEncoding::Utf8, false, false}, capped, control);
  CHECK(cut.truncated && cut.hits.size() == 2);
}

}

TEST_MAIN({ run(); })
