#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "json.hpp"

namespace frt::client {

inline const Json* jfield(const Json& obj, std::string_view key) { return obj.find(key); }

inline std::string jstr(const Json& obj, std::string_view key, std::string fallback = {}) {
  const Json* v = obj.find(key);
  return v && v->is_string() ? v->as_string() : fallback;
}

inline bool jbool(const Json& obj, std::string_view key, bool fallback = false) {
  const Json* v = obj.find(key);
  return v && v->is_bool() ? v->as_bool() : fallback;
}

inline long long jint(const Json& obj, std::string_view key, long long fallback = 0) {
  const Json* v = obj.find(key);
  return v && v->is_number() ? v->as_i64() : fallback;
}

inline unsigned long long juint(const Json& obj, std::string_view key,
                                unsigned long long fallback = 0) {
  const Json* v = obj.find(key);
  if (!v || !v->is_number()) return fallback;
  return v->as_u64(fallback);
}

inline std::vector<std::string> jstrs(const Json& obj, std::string_view key) {
  std::vector<std::string> out;
  const Json* v = obj.find(key);
  if (!v || !v->is_array()) return out;
  for (const auto& item : v->items()) {
    if (item.is_string()) out.push_back(item.as_string());
  }
  return out;
}

inline std::string join(const std::vector<std::string>& values, const std::string& sep) {
  std::string out;
  for (std::size_t i = 0; i < values.size(); ++i) {
    if (i) out += sep;
    out += values[i];
  }
  return out;
}

}  // namespace frt::client
