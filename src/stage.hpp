#pragma once

#include <string>
#include <vector>

#include "model.hpp"

namespace frt {

struct StageResult {
  bool ok = false;
  std::string error;
  fs::path dir;
  std::vector<ApkInfo> apks;
  std::size_t copied = 0;
};

fs::path default_cache_root();
fs::path default_stage_root();

// Copy the selected APKs into a private snapshot, renaming each file to the
// canonical <appid>_<versionCode>.apk.  All later checks and the publish use
// these paths, so the build directory can change while the tool runs.
StageResult stage_apks(const std::vector<ApkInfo>& apks, const fs::path& root = {});

void cleanup_stage(const fs::path& dir);

}  // namespace frt
