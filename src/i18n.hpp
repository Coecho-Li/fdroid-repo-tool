#pragma once

#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include "model.hpp"

namespace frt {

// A BCP 47-ish language tag stored in lower-case hyphenated form ("en-us",
// "zh-cn", "de"). Kept as a small value type so existing code using
// Lang::En / Lang::Zh keeps working while Weblate can add new po/<lang>.po
// catalogs without code changes.
struct Lang {
  std::string code;

  Lang() = default;
  explicit Lang(std::string value) : code(std::move(value)) {}

  bool operator==(const Lang& other) const { return code == other.code; }
  bool operator!=(const Lang& other) const { return code != other.code; }

  static const Lang En;
  static const Lang Zh;
};

// `setting` is "auto", "en", "en-US", "zh", "zh-CN", or any language with a
// po/<lang>.po catalog. "auto" follows LC_ALL/LC_MESSAGES/LANGUAGE/LANG and
// falls back to English.
void set_language_setting(const std::string& setting);
Lang current_language();
std::string language_code();
const std::vector<std::string>& supported_languages();

// Returns the canonical tag ("zh-CN", "de-DE", ...) when the language is
// available (English or backed by a .po catalog), or an empty string.
std::string normalize_language_tag(std::string raw);
bool language_available(const std::string& setting);
// Short display label for a language switcher ("中文", "EN", or the tag).
std::string language_label(const std::string& code);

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
