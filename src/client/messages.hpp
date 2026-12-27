#pragma once

#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace frt::client {

std::string ctr(std::string_view key);
std::string ctr_lang(std::string_view key, bool zh);
std::string ctr_args(std::string_view key, const std::vector<std::string>& args);

namespace detail {
inline std::string to_str(const std::string& s) { return s; }
inline std::string to_str(std::string_view s) { return std::string(s); }
inline std::string to_str(const char* s) { return s ? std::string(s) : std::string{}; }
inline std::string to_str(bool b) { return b ? "true" : "false"; }
template <typename T, typename = std::enable_if_t<std::is_integral_v<T>>>
std::string to_str(T v) { return std::to_string(v); }
}  // namespace detail

template <typename... Args>
std::string ctrf(std::string_view key, Args&&... args) {
  std::vector<std::string> v;
  v.reserve(sizeof...(Args));
  (v.push_back(detail::to_str(args)), ...);
  return ctr_args(key, v);
}

}  // namespace frt::client
