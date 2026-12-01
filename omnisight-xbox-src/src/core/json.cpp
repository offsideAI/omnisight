#include "core/json.h"

#include <cstdlib>
#include <cstring>

namespace omni {

const JsonValue& JsonValue::nullValue() {
  static const JsonValue kNull;
  return kNull;
}

const JsonValue& JsonValue::operator[](std::string_view key) const {
  if (type_ == Type::Object) {
    for (const auto& member : members_) {
      if (member.first == key) return member.second;
    }
  }
  return nullValue();
}

bool JsonValue::has(std::string_view key) const {
  if (type_ != Type::Object) return false;
  for (const auto& member : members_) {
    if (member.first == key) return true;
  }
  return false;
}

class JsonParser {
 public:
  explicit JsonParser(std::string_view text) : text_(text) {}

  bool parse(JsonValue* out, std::string* error) {
    skipWhitespace();
    if (!parseValue(out, 0)) return fail(error);
    skipWhitespace();
    if (pos_ != text_.size()) {
      message_ = "trailing characters";
      return fail(error);
    }
    return true;
  }

 private:
  static constexpr int kMaxDepth = 64;

  bool fail(std::string* error) {
    if (error) *error = message_ + " at byte " + std::to_string(pos_);
    return false;
  }

  bool error(const char* message) {
    message_ = message;
    return false;
  }

  void skipWhitespace() {
    while (pos_ < text_.size()) {
      const char c = text_[pos_];
      if (c != ' ' && c != '\n' && c != '\r' && c != '\t') break;
      ++pos_;
    }
  }

  bool literal(std::string_view word) {
    if (text_.substr(pos_, word.size()) != word) return false;
    pos_ += word.size();
    return true;
  }

  bool parseValue(JsonValue* out, int depth) {
    if (depth > kMaxDepth) return error("nesting too deep");
    if (pos_ >= text_.size()) return error("unexpected end");
    const char c = text_[pos_];
    if (c == '{') return parseObject(out, depth);
    if (c == '[') return parseArray(out, depth);
    if (c == '"') {
      out->type_ = JsonValue::Type::String;
      return parseString(&out->string_);
    }
    if (c == 't') {
      if (!literal("true")) return error("bad literal");
      out->type_ = JsonValue::Type::Bool;
      out->bool_ = true;
      return true;
    }
    if (c == 'f') {
      if (!literal("false")) return error("bad literal");
      out->type_ = JsonValue::Type::Bool;
      out->bool_ = false;
      return true;
    }
    if (c == 'n') {
      if (!literal("null")) return error("bad literal");
      out->type_ = JsonValue::Type::Null;
      return true;
    }
    return parseNumber(out);
  }

  bool parseNumber(JsonValue* out) {
    const size_t start = pos_;
    if (pos_ < text_.size() && text_[pos_] == '-') ++pos_;
    size_t digits = 0;
    while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') { ++pos_; ++digits; }
    if (digits == 0) return error("bad number");
    if (pos_ < text_.size() && text_[pos_] == '.') {
      ++pos_;
      size_t frac = 0;
      while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') { ++pos_; ++frac; }
      if (frac == 0) return error("bad number");
    }
    if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
      ++pos_;
      if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-')) ++pos_;
      size_t exp = 0;
      while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') { ++pos_; ++exp; }
      if (exp == 0) return error("bad number");
    }
    // strtod needs a terminator; numbers are short, so a stack copy is fine.
    char buffer[64];
    const size_t len = pos_ - start;
    if (len >= sizeof(buffer)) return error("number too long");
    std::memcpy(buffer, text_.data() + start, len);
    buffer[len] = 0;
    out->type_ = JsonValue::Type::Number;
    out->number_ = std::strtod(buffer, nullptr);
    return true;
  }

  static void appendUtf8(std::string* s, uint32_t cp) {
    if (cp < 0x80) {
      s->push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
      s->push_back(static_cast<char>(0xC0 | (cp >> 6)));
      s->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
      s->push_back(static_cast<char>(0xE0 | (cp >> 12)));
      s->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      s->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
      s->push_back(static_cast<char>(0xF0 | (cp >> 18)));
      s->push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
      s->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      s->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
  }

  bool parseHex4(uint32_t* out) {
    if (pos_ + 4 > text_.size()) return false;
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) {
      const char c = text_[pos_++];
      v <<= 4;
      if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
      else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
      else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(c - 'A' + 10);
      else return false;
    }
    *out = v;
    return true;
  }

  bool parseString(std::string* out) {
    ++pos_;  // opening quote
    out->clear();
    while (pos_ < text_.size()) {
      const char c = text_[pos_++];
      if (c == '"') return true;
      if (static_cast<unsigned char>(c) < 0x20) return error("control character in string");
      if (c != '\\') {
        out->push_back(c);
        continue;
      }
      if (pos_ >= text_.size()) break;
      const char e = text_[pos_++];
      switch (e) {
        case '"': out->push_back('"'); break;
        case '\\': out->push_back('\\'); break;
        case '/': out->push_back('/'); break;
        case 'b': out->push_back('\b'); break;
        case 'f': out->push_back('\f'); break;
        case 'n': out->push_back('\n'); break;
        case 'r': out->push_back('\r'); break;
        case 't': out->push_back('\t'); break;
        case 'u': {
          uint32_t cp = 0;
          if (!parseHex4(&cp)) return error("bad \\u escape");
          if (cp >= 0xD800 && cp <= 0xDBFF) {
            // High surrogate: a low surrogate must follow.
            uint32_t low = 0;
            if (pos_ + 2 <= text_.size() && text_[pos_] == '\\' && text_[pos_ + 1] == 'u') {
              pos_ += 2;
              if (!parseHex4(&low) || low < 0xDC00 || low > 0xDFFF) return error("bad surrogate pair");
              cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
            } else {
              cp = 0xFFFD;
            }
          } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
            cp = 0xFFFD;
          }
          appendUtf8(out, cp);
          break;
        }
        default:
          return error("bad escape");
      }
    }
    return error("unterminated string");
  }

  bool parseArray(JsonValue* out, int depth) {
    ++pos_;
    out->type_ = JsonValue::Type::Array;
    skipWhitespace();
    if (pos_ < text_.size() && text_[pos_] == ']') { ++pos_; return true; }
    for (;;) {
      out->array_.emplace_back();
      skipWhitespace();
      if (!parseValue(&out->array_.back(), depth + 1)) return false;
      skipWhitespace();
      if (pos_ >= text_.size()) return error("unterminated array");
      const char c = text_[pos_++];
      if (c == ']') return true;
      if (c != ',') return error("expected , or ]");
    }
  }

  bool parseObject(JsonValue* out, int depth) {
    ++pos_;
    out->type_ = JsonValue::Type::Object;
    skipWhitespace();
    if (pos_ < text_.size() && text_[pos_] == '}') { ++pos_; return true; }
    for (;;) {
      skipWhitespace();
      if (pos_ >= text_.size() || text_[pos_] != '"') return error("expected member name");
      std::string key;
      if (!parseString(&key)) return false;
      skipWhitespace();
      if (pos_ >= text_.size() || text_[pos_] != ':') return error("expected :");
      ++pos_;
      skipWhitespace();
      out->members_.emplace_back(std::move(key), JsonValue());
      if (!parseValue(&out->members_.back().second, depth + 1)) return false;
      skipWhitespace();
      if (pos_ >= text_.size()) return error("unterminated object");
      const char c = text_[pos_++];
      if (c == '}') return true;
      if (c != ',') return error("expected , or }");
    }
  }

  std::string_view text_;
  size_t pos_ = 0;
  std::string message_ = "invalid JSON";
};

bool parseJson(std::string_view text, JsonValue* out, std::string* error) {
  JsonValue value;
  JsonParser parser(text);
  if (!parser.parse(&value, error)) {
    *out = JsonValue();
    return false;
  }
  *out = std::move(value);
  return true;
}

}  // namespace omni
