#include "json.hpp"

#include <cerrno>
#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace frt {
namespace {

struct Parser {
  std::string_view s;
  std::size_t i = 0;
  std::string error;

  bool fail(const std::string& msg) {
    if (error.empty()) {
      error = msg + " at byte " + std::to_string(i);
    }
    return false;
  }

  void skip_ws() {
    while (i < s.size()) {
      char c = s[i];
      if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
        ++i;
      } else {
        break;
      }
    }
  }

  bool literal(std::string_view word) {
    if (s.substr(i, word.size()) != word) return fail("invalid literal");
    i += word.size();
    return true;
  }

  bool parse_string(std::string& out) {
    if (i >= s.size() || s[i] != '"') return fail("expected string");
    ++i;
    out.clear();
    while (i < s.size()) {
      unsigned char c = static_cast<unsigned char>(s[i++]);
      if (c == '"') return true;
      if (c == '\\') {
        if (i >= s.size()) return fail("unterminated escape");
        char e = s[i++];
        switch (e) {
          case '"': out.push_back('"'); break;
          case '\\': out.push_back('\\'); break;
          case '/': out.push_back('/'); break;
          case 'b': out.push_back('\b'); break;
          case 'f': out.push_back('\f'); break;
          case 'n': out.push_back('\n'); break;
          case 'r': out.push_back('\r'); break;
          case 't': out.push_back('\t'); break;
          case 'u': {
            if (i + 4 > s.size()) return fail("bad \\u escape");
            unsigned cp = 0;
            for (int k = 0; k < 4; ++k) {
              char h = s[i++];
              cp <<= 4;
              if (h >= '0' && h <= '9') cp |= static_cast<unsigned>(h - '0');
              else if (h >= 'a' && h <= 'f') cp |= static_cast<unsigned>(h - 'a' + 10);
              else if (h >= 'A' && h <= 'F') cp |= static_cast<unsigned>(h - 'A' + 10);
              else return fail("bad hex digit in \\u escape");
            }
            // UTF-8 encode.  Surrogate pairs are not needed by F-Droid index
            // fields in practice, but encode them as replacement-free UTF-8
            // when they appear consecutively.
            if (cp >= 0xD800 && cp <= 0xDBFF && i + 6 <= s.size() &&
                s[i] == '\\' && s[i + 1] == 'u') {
              std::size_t save = i;
              i += 2;
              unsigned lo = 0;
              bool ok = true;
              for (int k = 0; k < 4; ++k) {
                char h = s[i++];
                lo <<= 4;
                if (h >= '0' && h <= '9') lo |= static_cast<unsigned>(h - '0');
                else if (h >= 'a' && h <= 'f') lo |= static_cast<unsigned>(h - 'a' + 10);
                else if (h >= 'A' && h <= 'F') lo |= static_cast<unsigned>(h - 'A' + 10);
                else ok = false;
              }
              if (ok && lo >= 0xDC00 && lo <= 0xDFFF) {
                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
              } else {
                i = save;
              }
            }
            if (cp <= 0x7F) {
              out.push_back(static_cast<char>(cp));
            } else if (cp <= 0x7FF) {
              out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
              out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            } else if (cp <= 0xFFFF) {
              out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
              out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
              out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            } else {
              out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
              out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
              out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
              out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            }
            break;
          }
          default: return fail("bad escape");
        }
        continue;
      }
      if (c < 0x20) return fail("control character in string");
      out.push_back(static_cast<char>(c));
    }
    return fail("unterminated string");
  }

  bool parse_number() {
    if (i < s.size() && (s[i] == '-' || s[i] == '+')) ++i;
    bool digits = false;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
      ++i;
      digits = true;
    }
    if (i < s.size() && s[i] == '.') {
      ++i;
      while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
        ++i;
        digits = true;
      }
    }
    if (digits && i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
      ++i;
      if (i < s.size() && (s[i] == '-' || s[i] == '+')) ++i;
      while (i < s.size() && s[i] >= '0' && s[i] <= '9') ++i;
    }
    if (!digits) return fail("invalid number");
    return true;
  }

  bool parse_value(Json& out, int depth) {
    if (depth > 200) return fail("nesting too deep");
    skip_ws();
    if (i >= s.size()) return fail("unexpected end of input");
    char c = s[i];
    if (c == '{') {
      ++i;
      out.type = Json::Type::Object;
      skip_ws();
      if (i < s.size() && s[i] == '}') {
        ++i;
        return true;
      }
      while (true) {
        skip_ws();
        std::string key;
        if (!parse_string(key)) return false;
        skip_ws();
        if (i >= s.size() || s[i] != ':') return fail("expected ':'");
        ++i;
        Json v;
        if (!parse_value(v, depth + 1)) return false;
        out.object.emplace(std::move(key), std::move(v));
        skip_ws();
        if (i >= s.size()) return fail("unterminated object");
        if (s[i] == ',') {
          ++i;
          continue;
        }
        if (s[i] == '}') {
          ++i;
          return true;
        }
        return fail("expected ',' or '}'");
      }
    }
    if (c == '[') {
      ++i;
      out.type = Json::Type::Array;
      skip_ws();
      if (i < s.size() && s[i] == ']') {
        ++i;
        return true;
      }
      while (true) {
        Json v;
        if (!parse_value(v, depth + 1)) return false;
        out.array.push_back(std::move(v));
        skip_ws();
        if (i >= s.size()) return fail("unterminated array");
        if (s[i] == ',') {
          ++i;
          continue;
        }
        if (s[i] == ']') {
          ++i;
          return true;
        }
        return fail("expected ',' or ']'");
      }
    }
    if (c == '"') {
      out.type = Json::Type::String;
      return parse_string(out.string);
    }
    if (s.substr(i, 4) == "true") {
      i += 4;
      out.type = Json::Type::Bool;
      out.boolean = true;
      return true;
    }
    if (s.substr(i, 5) == "false") {
      i += 5;
      out.type = Json::Type::Bool;
      out.boolean = false;
      return true;
    }
    if (s.substr(i, 4) == "null") {
      i += 4;
      out.type = Json::Type::Null;
      return true;
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
      out.type = Json::Type::Number;
      std::size_t start = i;
      if (!parse_number()) return false;
      out.number.assign(s.substr(start, i - start));
      return true;
    }
    return fail(std::string("unexpected character '") + c + "'");
  }
};

}  // namespace

const Json* Json::get(std::string_view key) const {
  if (type != Type::Object) return nullptr;
  auto it = object.find(std::string(key));
  return it == object.end() ? nullptr : &it->second;
}

long long Json::as_i64(long long def) const {
  if (type == Type::Number) {
    errno = 0;
    char* end = nullptr;
    long long v = std::strtoll(number.c_str(), &end, 10);
    if (errno == 0 && end != nullptr && *end == '\0') return v;
    // Fall back to a double for exponent forms; index values are integers.
    double d = std::strtod(number.c_str(), nullptr);
    if (std::isfinite(d)) return static_cast<long long>(d);
    return def;
  }
  if (type == Type::Bool) return boolean ? 1 : 0;
  return def;
}

bool Json::as_bool(bool def) const {
  if (type == Type::Bool) return boolean;
  if (type == Type::Number) return as_i64() != 0;
  return def;
}

Json Json::make_null() { return Json{}; }
Json Json::make_bool(bool v) { Json j; j.type = Type::Bool; j.boolean = v; return j; }
Json Json::make_int(long long v) { Json j; j.type = Type::Number; j.number = std::to_string(v); return j; }
Json Json::make_uint(unsigned long long v) { Json j; j.type = Type::Number; j.number = std::to_string(v); return j; }
Json Json::make_number(std::string lexical) { Json j; j.type = Type::Number; j.number = std::move(lexical); return j; }
Json Json::make_string(std::string v) { Json j; j.type = Type::String; j.string = std::move(v); return j; }
Json Json::make_array() { Json j; j.type = Type::Array; return j; }
Json Json::make_object() { Json j; j.type = Type::Object; return j; }

Json& Json::operator[](const std::string& key) {
  if (type != Type::Object) {
    type = Type::Object;
    boolean = false;
    number.clear();
    string.clear();
    array.clear();
    object.clear();
  }
  return object[key];
}

void Json::push_back(Json value) {
  if (type != Type::Array) {
    type = Type::Array;
    array.clear();
  }
  array.push_back(std::move(value));
}

std::size_t Json::size() const {
  if (type == Type::Array) return array.size();
  if (type == Type::Object) return object.size();
  return 0;
}

unsigned long long Json::as_u64(unsigned long long def) const {
  if (type == Type::Number) {
    errno = 0;
    char* end = nullptr;
    unsigned long long v = std::strtoull(number.c_str(), &end, 10);
    if (errno == 0 && end != nullptr && *end == '\0') return v;
    double d = std::strtod(number.c_str(), nullptr);
    if (std::isfinite(d) && d >= 0.0) return static_cast<unsigned long long>(d);
    return def;
  }
  if (type == Type::Bool) return boolean ? 1 : 0;
  return def;
}

double Json::as_double(double def) const {
  if (type == Type::Number) {
    char* end = nullptr;
    double d = std::strtod(number.c_str(), &end);
    if (end != number.c_str() && *end == '\0' && std::isfinite(d)) return d;
    return def;
  }
  if (type == Type::Bool) return boolean ? 1.0 : 0.0;
  return def;
}

std::string Json::dump() const {
  switch (type) {
    case Type::Null: return "null";
    case Type::Bool: return boolean ? "true" : "false";
    case Type::Number: return number.empty() ? "0" : number;
    case Type::String: return json_quote(string);
    case Type::Array: {
      std::string out = "[";
      for (std::size_t i = 0; i < array.size(); ++i) {
        if (i) out.push_back(',');
        out += array[i].dump();
      }
      out.push_back(']');
      return out;
    }
    case Type::Object: {
      std::string out = "{";
      bool first = true;
      for (const auto& [k, v] : object) {
        if (!first) out.push_back(',');
        first = false;
        out += json_quote(k);
        out.push_back(':');
        out += v.dump();
      }
      out.push_back('}');
      return out;
    }
  }
  return "null";
}

bool json_parse(std::string_view text, Json& out, std::string* error) {
  Parser p{};
  p.s = text;
  Json root;
  if (!p.parse_value(root, 0)) {
    if (error) *error = p.error;
    return false;
  }
  p.skip_ws();
  if (p.i != text.size()) {
    if (error) *error = "trailing data at byte " + std::to_string(p.i);
    return false;
  }
  out = std::move(root);
  return true;
}

bool json_parse_file(const std::string& path, Json& out, std::string* error) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    if (error) *error = path + ": cannot open";
    return false;
  }
  std::ostringstream os;
  os << in.rdbuf();
  return json_parse(os.str(), out, error);
}

std::string json_quote(const std::string& s) {
  std::string out = "\"";
  for (unsigned char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof buf, "\\u%04x", c);
          out += buf;
        } else {
          out.push_back(static_cast<char>(c));
        }
    }
  }
  out += '"';
  return out;
}

}  // namespace frt
