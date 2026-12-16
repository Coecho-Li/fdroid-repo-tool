#pragma once

#include <vector>

#include "model.hpp"

namespace frt {

// Scan `dir` for *.apk and read package/version/signature information.
// `max_depth` follows scan_depth semantics: 1 = only the top directory,
// 0 = unlimited.
std::vector<ApkInfo> scan_apks(const fs::path& dir, int max_depth = 3, bool use_cache = true);

// Re-read one APK (used by tests and by the picker after staging).
ApkInfo read_apk(const fs::path& path, bool use_cache = true);

std::string apk_canonical_name(const std::string& appid, long long version_code);
std::string short_fingerprint(const std::string& sha256);

}  // namespace frt
