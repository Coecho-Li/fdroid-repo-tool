#pragma once

#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include "model.hpp"

namespace frt {

enum class Lang { En, Zh };

// `setting` is "auto", "en", "en-US", "zh", "zh-CN" ...  "auto" follows
// LC_ALL/LC_MESSAGES/LANG and falls back to English.
void set_language_setting(const std::string& setting);
Lang current_language();
std::string language_code();
const std::vector<std::string>& supported_languages();

std::string tr(std::string_view key);
std::string tr_args(std::string_view key, const std::vector<std::string>& args);

namespace i18n_detail {

inline std::string to_str(const std::string& s) { return s; }
inline std::string to_str(std::string_view s) { return std::string(s); }
inline std::string to_str(const char* s) { return s ? std::string(s) : std::string{}; }
inline std::string to_str(const fs::path& p) { return p.string(); }
inline std::string to_str(bool b) { return b ? "true" : "false"; }
template <typename T, typename = std::enable_if_t<std::is_integral_v<T>>>
std::string to_str(T v) { return std::to_string(v); }

}  // namespace i18n_detail

template <typename... Args>
std::string trf(std::string_view key, Args&&... args) {
  std::vector<std::string> v;
  v.reserve(sizeof...(Args));
  (v.push_back(i18n_detail::to_str(std::forward<Args>(args))), ...);
  return tr_args(key, v);
}

}  // namespace frt
