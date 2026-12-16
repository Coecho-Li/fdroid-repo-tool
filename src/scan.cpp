#include "scan.hpp"

#include <algorithm>
#include <map>
#include <set>

namespace frt {

std::vector<AppSet> group_apks(const std::vector<ApkInfo>& apks) {
  std::map<std::string, AppSet> by_app;
  for (std::size_t i = 0; i < apks.size(); ++i) {
    const ApkInfo& a = apks[i];
    std::string id = a.package;
    if (id.empty()) id = a.path.stem().string();
    auto& s = by_app[id];
    s.appid = id;
    s.apks.push_back(i);
  }
  std::vector<AppSet> out;
  for (auto& [id, set] : by_app) {
    (void)id;
    for (std::size_t idx : set.apks) {
      const ApkInfo& a = apks[idx];
      if (a.version_code > set.newest_version_code) {
        set.newest_version_code = a.version_code;
        set.newest_version_name = a.version_name;
      }
    }
    std::sort(set.apks.begin(), set.apks.end(), [&](std::size_t x, std::size_t y) {
      const ApkInfo& a = apks[x];
      const ApkInfo& b = apks[y];
      if (a.version_code != b.version_code) return a.version_code > b.version_code;
      return a.path < b.path;
    });
    out.push_back(std::move(set));
  }
  std::sort(out.begin(), out.end(), [](const AppSet& a, const AppSet& b) {
    return a.appid < b.appid;
  });
  return out;
}

Selection select_apks(const std::vector<ApkInfo>& apks, const std::vector<AppSet>& sets,
                      const std::vector<bool>& selected) {
  Selection sel;
  std::set<std::string> chosen;
  for (std::size_t i = 0; i < sets.size(); ++i) {
    if (i >= selected.size() || !selected[i]) continue;
    chosen.insert(sets[i].appid);
    sel.sets.push_back(sets[i]);
  }
  for (const auto& a : apks) {
    std::string id = a.package.empty() ? a.path.stem().string() : a.package;
    if (chosen.count(id)) sel.apks.push_back(a);
  }
  return sel;
}

SetStatus compare_with_repo(const AppSet& set, const std::vector<ApkInfo>& all,
                            const RepoState& state) {
  auto it = state.apps.find(set.appid);
  if (!state.ok || it == state.apps.end() || it->second.versions.empty()) return SetStatus::New;

  long long published = 0;
  for (const auto& [vc, v] : it->second.versions) {
    (void)v;
    if (vc > published) published = vc;
  }
  if (set.newest_version_code > published) return SetStatus::Upgrade;
  if (set.newest_version_code < published) return SetStatus::Downgrade;

  // Same newest versionCode: compare the hash so a rebuilt APK is visible as
  // "same version, different content" rather than silently "up to date".
  auto ver = it->second.versions.find(set.newest_version_code);
  if (ver != it->second.versions.end()) {
    for (std::size_t idx : set.apks) {
      if (all[idx].version_code != set.newest_version_code) continue;
      if (!ver->second.sha256.empty() && !all[idx].sha256.empty() &&
          ver->second.sha256 != all[idx].sha256) {
        return SetStatus::Upgrade;
      }
    }
  }
  return SetStatus::Same;
}

const char* set_status_key(SetStatus s) {
  switch (s) {
    case SetStatus::New: return "sources.status.new";
    case SetStatus::Upgrade: return "sources.status.upgrade";
    case SetStatus::Downgrade: return "sources.status.downgrade";
    default: return "sources.status.same";
  }
}

}  // namespace frt
