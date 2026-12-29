#include "client/messages.hpp"

#include "i18n.hpp"

namespace frt::client {

std::string ctr_lang(std::string_view key, bool zh) {
  if (zh) {
    const Lang saved = frt::current_language();
    frt::set_language_setting("zh-CN");
    std::string value = frt::tr(key);
    frt::set_language_setting(saved.code);
    return value;
  }
  const Lang saved = frt::current_language();
  frt::set_language_setting("en-US");
  std::string value = frt::tr(key);
  frt::set_language_setting(saved.code);
  return value;
}

std::string ctr(std::string_view key) { return frt::tr(key); }

std::string ctr_args(std::string_view key, const std::vector<std::string>& args) {
  return frt::tr_args(key, args);
}

}  // namespace frt::client
