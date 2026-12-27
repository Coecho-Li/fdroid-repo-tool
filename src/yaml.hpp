#pragma once

#include <map>
#include <string>
#include <vector>

#include "model.hpp"

namespace frt {

bool python_ready(std::string* detail = nullptr);
bool python_yaml_ready(std::string* detail = nullptr);

// Read config.yml in the repository.  The file is YAML, but fdroidserver
// configs are a flat map of scalars, so a helper turns it into JSON for us.
FdroidConfig load_fdroid_config(const Repo& repo);

// Read metadata/<appid>.yml.  A missing file yields exists=false/ok=true.
MetadataInfo load_metadata(const Repo& repo, const std::string& appid);
std::map<std::string, MetadataInfo> load_metadata_for(const Repo& repo,
                                                      const std::vector<std::string>& appids);

// Versions written into a generated metadata skeleton's Builds list.
struct SkeletonBuild {
  long long version_code = 0;
  std::string version_name;
};

// Write a minimal skeleton metadata file populated from the APK (Name and
// Builds).  Used only when policy.create_metadata is enabled; an existing file
// is never overwritten.
bool write_metadata_skeleton(const Repo& repo, const std::string& appid,
                             const std::string& display_name,
                             const std::vector<SkeletonBuild>& builds, std::string* error);

// Fields edited by the web UI.  Only keys present in `fields` are replaced;
// everything else in the existing YAML (Binaries, AllowedAPKSigningKeys, ...)
// is preserved.
struct MetadataEdit {
  std::string name;
  std::string summary;
  std::string description;
  std::string license;
  std::vector<std::string> categories;
  std::string source_code;
  std::string issue_tracker;
  std::string website;
  std::string author_name;
  // Optional Builds entry to add/update (versionCode 0 means "leave as is").
  long long version_code = 0;
  std::string version_name;
};

bool save_metadata(const Repo& repo, const std::string& appid, const MetadataEdit& edit,
                   std::string* error);

// Atomically replace metadata/<appid>.yml with verbatim YAML after validating
// that it parses as a top-level mapping.  Used by the API metadata upload.
bool save_metadata_raw(const Repo& repo, const std::string& appid,
                       const std::string& content, std::string* error);

fs::path metadata_path(const Repo& repo, const std::string& appid);

}  // namespace frt
