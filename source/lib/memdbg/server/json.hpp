#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace memdbg::json {

class Value {
public:
  enum class Kind : uint8_t { Null, Bool, Number, String, Array, Object };

  Value() = default;
  Value(bool value) : kind_(Kind::Bool), boolean_(value) {}
  Value(int value) : Value(static_cast<int64_t>(value)) {}
  Value(int64_t value);
  Value(uint64_t value);
  Value(double value);
  Value(const char *text) : kind_(Kind::String), text_(text) {}
  Value(std::string text) : kind_(Kind::String), text_(std::move(text)) {}
  Value(std::string_view text) : kind_(Kind::String), text_(text) {}
  Value(const Value &);
  Value(Value &&) noexcept;
  Value &operator=(Value);
  ~Value();

  static Value array();
  static Value object();
  static Value number(std::string literal);

  Kind kind() const { return kind_; }
  bool is_null() const { return kind_ == Kind::Null; }
  bool is_bool() const { return kind_ == Kind::Bool; }
  bool is_number() const { return kind_ == Kind::Number; }
  bool is_string() const { return kind_ == Kind::String; }
  bool is_array() const { return kind_ == Kind::Array; }
  bool is_object() const { return kind_ == Kind::Object; }

  bool boolean() const { return boolean_; }
  const std::string &text() const { return text_; }
  const std::vector<Value> &items() const { return items_; }
  const std::vector<std::string> &keys() const { return keys_; }

  const Value *find(std::string_view key) const;
  Value &push(Value item);
  Value &set(std::string key, Value value);

private:
  Kind kind_ = Kind::Null;
  bool boolean_ = false;
  std::string text_;
  std::vector<Value> items_;
  std::vector<std::string> keys_;
};

struct ParseLimits {
  size_t max_depth = 32;
};

bool parse(std::string_view text, Value &out, std::string &error, ParseLimits limits = {});

std::string serialize(const Value &value);

}
