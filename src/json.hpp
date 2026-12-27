#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace frt {

// A small JSON reader/writer.  Numbers keep their lexical form so large
// versionCodes cannot lose precision through a double.  The parser is used for
// index-v2.json and helper scripts; the constructors/dump() are used by the
// /api/v1 server and the standalone client.
struct Json {
  enum class Type { Null, Bool, Number, String, Array, Object };

  Type type = Type::Null;
  bool boolean = false;
  std::string number;  // lexical form
  std::string string;
  std::vector<Json> array;
  std::map<std::string, Json> object;

  static Json make_null();
  static Json make_bool(bool v);
  static Json make_int(long long v);
  static Json make_uint(unsigned long long v);
  static Json make_number(std::string lexical);
  static Json make_string(std::string v);
  static Json make_array();
  static Json make_object();

  const Json* get(std::string_view key) const;
  const Json* find(std::string_view key) const { return get(key); }
  bool contains(std::string_view key) const { return get(key) != nullptr; }
  bool is_null() const { return type == Type::Null; }
  bool is_object() const { return type == Type::Object; }
  bool is_array() const { return type == Type::Array; }
  bool is_string() const { return type == Type::String; }
  bool is_number() const { return type == Type::Number; }
  bool is_bool() const { return type == Type::Bool; }

  // Mutable accessors used when building API responses.
  Json& operator[](const std::string& key);
  void push_back(Json value);
  std::size_t size() const;

  std::string as_string() const {
    if (type == Type::String) return string;
    if (type == Type::Number) return number;
    if (type == Type::Bool) return boolean ? "true" : "false";
    return {};
  }
  long long as_i64(long long def = 0) const;
  unsigned long long as_u64(unsigned long long def = 0) const;
  double as_double(double def = 0.0) const;
  bool as_bool(bool def = false) const;
  std::string dump() const;

  const std::map<std::string, Json>& fields() const { return object; }
  const std::vector<Json>& items() const { return array; }
};

bool json_parse(std::string_view text, Json& out, std::string* error);
bool json_parse_file(const std::string& path, Json& out, std::string* error);

// Escape a string for JSON output (used by tests and the helper protocol).
std::string json_quote(const std::string& s);

}  // namespace frt
