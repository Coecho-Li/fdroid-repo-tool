#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace frt {

// A small JSON reader.  It is deliberately read-only: index-v2.json and the
// helper scripts only need to be decoded, never written.  Numbers keep their
// lexical form so large versionCodes cannot lose precision through a double.
struct Json {
  enum class Type { Null, Bool, Number, String, Array, Object };

  Type type = Type::Null;
  bool boolean = false;
  std::string number;  // lexical form
  std::string string;
  std::vector<Json> array;
  std::map<std::string, Json> object;

  const Json* get(std::string_view key) const;
  bool is_object() const { return type == Type::Object; }
  bool is_array() const { return type == Type::Array; }
  bool is_string() const { return type == Type::String; }
  bool is_number() const { return type == Type::Number; }
  bool is_bool() const { return type == Type::Bool; }

  std::string as_string() const {
    if (type == Type::String) return string;
    if (type == Type::Number) return number;
    if (type == Type::Bool) return boolean ? "true" : "false";
    return {};
  }
  long long as_i64(long long def = 0) const;
  bool as_bool(bool def = false) const;

  const std::map<std::string, Json>& fields() const { return object; }
  const std::vector<Json>& items() const { return array; }
};

bool json_parse(std::string_view text, Json& out, std::string* error);
bool json_parse_file(const std::string& path, Json& out, std::string* error);

// Escape a string for JSON output (used by tests and the helper protocol).
std::string json_quote(const std::string& s);

}  // namespace frt
