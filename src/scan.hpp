#pragma once

#include <string>
#include <vector>

#include "model.hpp"

namespace frt {

// One app in the incoming artifacts: all APKs with the same package name.
struct AppSet {
  std::string appid;
  std::vector<std::size_t> apks;
  std::string newest_version_name;
  long long newest_version_code = 0;
  bool has_apk() const { return !apks.empty(); }
};

std::vector<AppSet> group_apks(const std::vector<ApkInfo>& apks);

struct Selection {
  std::vector<AppSet> sets;
  std::vector<ApkInfo> apks;
};

Selection select_apks(const std::vector<ApkInfo>& apks, const std::vector<AppSet>& sets,
                      const std::vector<bool>& selected);

enum class SetStatus { New, Upgrade, Downgrade, Same };

SetStatus compare_with_repo(const AppSet& set, const std::vector<ApkInfo>& all,
                            const RepoState& state);

const char* set_status_key(SetStatus s);

}  // namespace frt
