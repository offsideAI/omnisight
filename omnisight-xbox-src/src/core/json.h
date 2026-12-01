// A small, strict JSON reader for the provider payloads (ADS-B, USGS GeoJSON).
// It builds a DOM; payloads are a few megabytes at most and are parsed on a
// worker thread, so a DOM keeps the layer code simple.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace omni {

class JsonValue {
 public:
  enum class Type { Null, Bool, Number, String, Array, Object };

  JsonValue() = default;

  Type type() const { return type_; }
  bool isNull() const { return type_ == Type::Null; }
  bool isNumber() const { return type_ == Type::Number; }
  bool isString() const { return type_ == Type::String; }
  bool isArray() const { return type_ == Type::Array; }
  bool isObject() const { return type_ == Type::Object; }
  bool isBool() const { return type_ == Type::Bool; }

  double number(double fallback = 0.0) const { return type_ == Type::Number ? number_ : fallback; }
  bool boolean(bool fallback = false) const { return type_ == Type::Bool ? bool_ : fallback; }
  const std::string& string() const { return string_; }
  /** The string value, or `fallback` when this is not a string. */
  std::string stringOr(std::string_view fallback) const {
    return type_ == Type::String ? string_ : std::string(fallback);
  }

  const std::vector<JsonValue>& array() const { return array_; }
  size_t size() const { return type_ == Type::Array ? array_.size() : 0; }
  const JsonValue& operator[](size_t i) const { return i < array_.size() ? array_[i] : nullValue(); }

  /** Member lookup; a missing key (or a non-object) yields a shared null value. */
  const JsonValue& operator[](std::string_view key) const;
  bool has(std::string_view key) const;

  static const JsonValue& nullValue();

 private:
  friend class JsonParser;
  Type type_ = Type::Null;
  bool bool_ = false;
  double number_ = 0;
  std::string string_;
  std::vector<JsonValue> array_;
  std::vector<std::pair<std::string, JsonValue>> members_;
};

/**
 * Parse a complete JSON document. Returns false and fills `error` (with a byte
 * offset) on malformed input; `out` is then left null.
 */
bool parseJson(std::string_view text, JsonValue* out, std::string* error = nullptr);

}  // namespace omni
