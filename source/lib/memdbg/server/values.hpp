#pragma once

#include "server/api.hpp"
#include "server/json.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace memdbg::api {

const char *type_name(ValueType type);
bool parse_type(std::string_view name, ValueType &out);
bool parse_compare(std::string_view name, Compare &out);

std::string hex_address(Address address);
std::string hex_offset(int64_t offset);

bool parse_u64(const json::Value &value, uint64_t &out);
bool parse_i64(const json::Value &value, int64_t &out);

std::string hex_bytes(const uint8_t *data, size_t size);
bool parse_hex_bytes(std::string_view text, std::vector<uint8_t> &out);
bool parse_pattern(std::string_view text, std::vector<uint8_t> &bytes, std::vector<uint8_t> &mask);

bool encode_value(ValueType type, const json::Value &value, std::vector<uint8_t> &out,
                  int *decimals, std::string &error);
json::Value decode_value(ValueType type, const uint8_t *data, size_t size);

}
