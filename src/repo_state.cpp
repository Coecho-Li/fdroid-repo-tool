#include "repo_state.hpp"

#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>

#include "config.hpp"
#include "json.hpp"

namespace frt {
namespace {

std::string pick_string(const Json* obj, const char* key) {
  if (obj == nullptr) return {};
  const Json* v = obj->get(key);
  return v ? v->as_string() : std::string{};
}

long long pick_i64(const Json* obj, const char* key) {
  if (obj == nullptr) return 0;
  const Json* v = obj->get(key);
  return v ? v->as_i64() : 0;
}

std::string first_signer(const Json* manifest) {
  if (manifest == nullptr) return {};
  const Json* signer = manifest->get("signer");
  if (signer == nullptr) return {};
  const Json* list = signer->get("sha256");
  if (list == nullptr || !list->is_array() || list->items().empty()) return {};
  std::string s = list->items().front().as_string();
  std::string out;
  for (char c : s) {
    if (std::isxdigit(static_cast<unsigned char>(c))) out.push_back(static_cast<char>(std::tolower(c)));
  }
  return out;
}

}  // namespace

RepoState load_repo_state(const Repo& repo) {
  RepoState st;
  st.index_path = repo_index_path(repo);
  std::error_code ec;
  if (!fs::exists(st.index_path, ec)) {
    st.ok = true;  // an empty repository is a valid first-publish target
    return st;
  }
  st.exists = true;

  Json j;
  std::string err;
  if (!json_parse_file(st.index_path.string(), j, &err)) {
    st.error = err;
    return st;
  }
  if (!j.is_object()) {
    st.error = "index-v2.json is not an object";
    return st;
  }
  if (const Json* repo_obj = j.get("repo"); repo_obj && repo_obj->is_object()) {
    st.timestamp = pick_i64(repo_obj, "timestamp");
    st.metadata_version = static_cast<int>(pick_i64(repo_obj, "version"));
    st.address = pick_string(repo_obj, "address");
  }

  const Json* packages = j.get("packages");
  if (packages == nullptr || !packages->is_object()) {
    st.error = "index-v2.json has no packages object";
    return st;
  }
  for (const auto& [appid, appobj] : packages->fields()) {
    if (!appobj.is_object()) continue;
    PublishedApp app;
    app.appid = appid;
    if (const Json* meta = appobj.get("metadata"); meta && meta->is_object()) {
      app.preferred_signer = pick_string(meta, "preferredSigner");
      if (const Json* icons = meta->get("icon"); icons && icons->is_object()) {
        for (const auto& [locale, entry] : icons->fields()) {
          if (!entry.is_object()) continue;
          PublishedIcon icon;
          icon.locale = locale;
          icon.file_name = pick_string(&entry, "name");
          if (!icon.file_name.empty() && icon.file_name.front() == '/') {
            icon.file_name.erase(0, 1);
          }
          icon.sha256 = pick_string(&entry, "sha256");
          icon.size = static_cast<std::uint64_t>(pick_i64(&entry, "size"));
          if (!icon.file_name.empty()) app.icons.push_back(std::move(icon));
        }
      }
    }
    const Json* versions = appobj.get("versions");
    if (versions != nullptr && versions->is_object()) {
      for (const auto& [key, ver] : versions->fields()) {
        if (!ver.is_object()) continue;
        PublishedVersion v;
        char* end = nullptr;
        v.version_code = std::strtoll(key.c_str(), &end, 10);
        const Json* file = ver.get("file");
        if (file && file->is_object()) {
          v.file_name = pick_string(file, "name");
          if (!v.file_name.empty() && v.file_name.front() == '/') v.file_name.erase(0, 1);
          v.sha256 = pick_string(file, "sha256");
          v.size = static_cast<std::uint64_t>(pick_i64(file, "size"));
        }
        const Json* manifest = ver.get("manifest");
        if (manifest && manifest->is_object()) {
          v.version_name = pick_string(manifest, "versionName");
          long long vc = pick_i64(manifest, "versionCode");
          if (vc != 0) v.version_code = vc;
          v.signer = first_signer(manifest);
        }
        if (const Json* added = ver.get("added")) v.added = added->as_i64();
        if (v.version_code > 0) app.versions[v.version_code] = std::move(v);
      }
    }
    st.apps[appid] = std::move(app);
  }
  st.ok = true;
  return st;
}

std::map<std::string, long long> published_latest(const RepoState& st) {
  std::map<std::string, long long> out;
  for (const auto& [id, app] : st.apps) {
    long long v = 0;
    for (const auto& [vc, ver] : app.versions) {
      (void)ver;
      if (vc > v) v = vc;
    }
    out[id] = v;
  }
  return out;
}

}  // namespace frt
