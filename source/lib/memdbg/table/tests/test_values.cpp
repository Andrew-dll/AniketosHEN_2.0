#include "memdbg/test.hpp"
#include "table/table.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace memdbg;

namespace {

bool round_trip(ValueType type, size_t length, const char *text, const char *expected) {
  std::vector<uint8_t> bytes;
  if (!table_parse_value(type, length, text, bytes)) return false;
  const std::string formatted = table_format_value(type, bytes.data(), bytes.size());
  if (formatted != expected)
    std::fprintf(stderr, "  got '%s' for '%s'\n", formatted.c_str(), text);
  return formatted == expected;
}

bool rejects(ValueType type, size_t length, const char *text) {
  std::vector<uint8_t> bytes;
  return !table_parse_value(type, length, text, bytes);
}

void test_values() {
  CHECK(round_trip(ValueType::I8, 0, "-128", "-128"));
  CHECK(round_trip(ValueType::I8, 0, "127", "127"));
  CHECK(rejects(ValueType::I8, 0, "128"));
  CHECK(rejects(ValueType::I8, 0, "-129"));
  CHECK(round_trip(ValueType::U8, 0, "255", "255"));
  CHECK(rejects(ValueType::U8, 0, "256"));
  CHECK(rejects(ValueType::U8, 0, "-1"));
  CHECK(round_trip(ValueType::U8, 0, " 0x7f ", "127"));
  CHECK(round_trip(ValueType::I16, 0, "-32768", "-32768"));
  CHECK(rejects(ValueType::I16, 0, "32768"));
  CHECK(round_trip(ValueType::U16, 0, "65535", "65535"));
  CHECK(rejects(ValueType::U16, 0, "65536"));
  CHECK(round_trip(ValueType::I32, 0, "-2147483648", "-2147483648"));
  CHECK(round_trip(ValueType::I32, 0, "0xFFFFFFFF", "-1"));
  CHECK(rejects(ValueType::I32, 0, "4294967295"));
  CHECK(round_trip(ValueType::I32, 0, "-0x10", "-16"));
  CHECK(round_trip(ValueType::I32, 0, "+5", "5"));
  CHECK(round_trip(ValueType::U32, 0, "4294967295", "4294967295"));
  CHECK(rejects(ValueType::U32, 0, "4294967296"));
  CHECK(round_trip(ValueType::I64, 0, "-9223372036854775808", "-9223372036854775808"));
  CHECK(rejects(ValueType::I64, 0, "9223372036854775808"));
  CHECK(round_trip(ValueType::U64, 0, "18446744073709551615", "18446744073709551615"));
  CHECK(rejects(ValueType::U64, 0, "18446744073709551616"));
  for (const char *bad : {"", " ", "-", "0x", "12a", "1 2", "1.5", "--1"})
    CHECK(rejects(ValueType::I32, 0, bad));

  CHECK(round_trip(ValueType::F32, 0, "0.1", "0.1"));
  CHECK(round_trip(ValueType::F32, 0, "-100.5", "-100.5"));
  CHECK(round_trip(ValueType::F32, 0, "16777217", "16777216"));
  CHECK(round_trip(ValueType::F32, 0, "1e-10", "1e-10"));
  CHECK(round_trip(ValueType::F32, 0, "inf", "inf"));
  CHECK(rejects(ValueType::F32, 0, "1e60"));
  CHECK(rejects(ValueType::F32, 0, "abc"));
  CHECK(round_trip(ValueType::F64, 0, "0.1", "0.1"));
  CHECK(round_trip(ValueType::F64, 0, "-3.141592653589793", "-3.141592653589793"));
  CHECK(round_trip(ValueType::F64, 0, "1e300", "1e+300"));
  CHECK(round_trip(ValueType::F64, 0, "-0", "-0"));
  CHECK(rejects(ValueType::F64, 0, ""));
  CHECK(rejects(ValueType::F64, 0, "1.5x"));
  CHECK(rejects(ValueType::F64, 0, "\n1"));
  CHECK(rejects(ValueType::F64, 0, "1e400"));
  for (uint32_t bits : {0x3dcccccdu, 0x00000001u, 0x7f7fffffu, 0x80000000u, 0x4b800001u,
                        0xc2c90000u}) {
    const auto *raw = reinterpret_cast<const uint8_t *>(&bits);
    std::vector<uint8_t> bytes;
    CHECK(table_parse_value(ValueType::F32, 0, table_format_value(ValueType::F32, raw, 4),
                            bytes) &&
          !std::memcmp(bytes.data(), raw, 4));
  }

  CHECK(round_trip(ValueType::Bytes, 4, "de ad,BE  ef", "DE AD BE EF"));
  CHECK(round_trip(ValueType::Bytes, 2, "0001", "00 01"));
  CHECK(rejects(ValueType::Bytes, 4, "DE AD BE"));
  CHECK(rejects(ValueType::Bytes, 2, "D E AD"));
  CHECK(rejects(ValueType::Bytes, 1, "GG"));
  CHECK(rejects(ValueType::Bytes, 0, ""));
  CHECK(rejects(ValueType::Bytes, kTableMaxValueLength + 1, "00"));

  const char *text = "Zażółć 日本 🎮";
  CHECK(round_trip(ValueType::Utf8, 32, text, text));
  CHECK(round_trip(ValueType::Utf16, 32, text, text));
  CHECK(round_trip(ValueType::Utf8, 8, "", ""));
  CHECK(rejects(ValueType::Utf8, 3, "abcd"));
  CHECK(rejects(ValueType::Utf8, 8, "\xff\xfe"));
  CHECK(rejects(ValueType::Utf8, 8, "\xc0\x80"));
  CHECK(rejects(ValueType::Utf8, 8, "\xed\xa0\x80"));
  CHECK(rejects(ValueType::Utf16, 8, "\xe2\x82"));
  CHECK(rejects(ValueType::Utf16, 7, "abc"));
  CHECK(rejects(ValueType::Utf16, 4, "abc"));

  std::vector<uint8_t> bytes;
  CHECK(table_parse_value(ValueType::Utf16, 8, "a🎮", bytes) &&
        bytes == std::vector<uint8_t>({'a', 0, 0x3c, 0xd8, 0xae, 0xdf, 0, 0}));
  CHECK(table_parse_value(ValueType::Utf8, 4, "ab", bytes) &&
        bytes == std::vector<uint8_t>({'a', 'b', 0, 0}));

  const uint8_t cut[] = {'a', 0xc5, 0xbc, 0xe6};
  CHECK(table_format_value(ValueType::Utf8, cut, 4) == "aż?");
  const uint8_t lone[] = {0x3c, 0xd8, 'b', 0, 0xae, 0xdf};
  CHECK(table_format_value(ValueType::Utf16, lone, 6) == "\xef\xbf\xbd" "b" "\xef\xbf\xbd");
  const uint8_t odd[] = {'a', 0, 'b'};
  CHECK(table_format_value(ValueType::Utf16, odd, 3) == "a");

  const int32_t minus = -5;
  const int32_t plus = 3;
  const uint32_t big = 0xfffffffbu;
  const uint32_t small = 3;
  const auto bytes_of = [](const auto &value) {
    return reinterpret_cast<const uint8_t *>(&value);
  };
  CHECK(table_compare_values(ValueType::I32, bytes_of(minus), bytes_of(plus)) < 0);
  CHECK(table_compare_values(ValueType::U32, bytes_of(big), bytes_of(small)) > 0);
  const float low = -1.5f;
  const float high = 2.0f;
  CHECK(table_compare_values(ValueType::F32, bytes_of(low), bytes_of(high)) < 0);
  CHECK(table_compare_values(ValueType::F32, bytes_of(high), bytes_of(high)) == 0);
  const uint8_t first[] = {0};
  const uint8_t second[] = {1};
  CHECK(table_compare_values(ValueType::Utf8, first, second) == 0);
}

}

TEST_MAIN(test_values())
