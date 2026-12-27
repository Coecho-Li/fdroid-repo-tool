#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace frt {

namespace fs = std::filesystem;

enum class Severity { Ok, Warn, Block };

struct Issue {
  Severity sev = Severity::Ok;
  std::string code;
  std::string msg;
  std::string detail;
  fs::path file;
};

// One APK found in the incoming artifact directory.
struct ApkInfo {
  fs::path path;
  std::string package;       // Android application id
  long long version_code = 0;
  std::string version_name;
  std::string label;
  int min_sdk = 0;
  int target_sdk = 0;
  bool debuggable = false;
  bool test_only = false;
  std::vector<std::string> abis;
  // SHA-256 of the signing certificate, lower-case, no colons.
  std::string signer;
  std::vector<std::string> signers;
  bool signature_ok = false;
  bool v1_signed = false;
  bool v2_signed = false;
  bool v3_signed = false;
  std::uint64_t size = 0;
  std::string sha256;
  std::string error;  // non-empty when the APK could not be read
  bool ok() const { return error.empty() && !package.empty() && version_code > 0; }
  // No signature scheme at all.  A signed-but-invalid APK is not unsigned.
  bool unsigned_apk() const {
    return signers.empty() && !v1_signed && !v2_signed && !v3_signed;
  }
};

struct BuildInfo {
  long long version_code = 0;
  std::string version_name;
  bool disable = false;
  bool binary = false;
  std::string commit;
};

// A parsed metadata/<appid>.yml.  The tool only needs the fields that affect
// publishing decisions; unknown fields are kept as raw scalars/lists.
struct MetadataInfo {
  std::string appid;
  fs::path path;
  bool exists = false;
  bool ok = false;
  std::string error;
  std::map<std::string, std::string> scalars;
  std::map<std::string, std::vector<std::string>> lists;
  std::vector<BuildInfo> builds;
  std::vector<std::string> allowed_keys;

  std::string get(const std::string& key) const {
    auto it = scalars.find(key);
    return it == scalars.end() ? std::string{} : it->second;
  }
  bool has(const std::string& key) const { return scalars.count(key) != 0; }
  std::string display_name() const {
    auto n = get("Name");
    if (n.empty()) n = get("AutoName");
    return n;
  }
};

// A published APK version, from repo/index-v2.json.
struct PublishedVersion {
  long long version_code = 0;
  std::string version_name;
  std::string file_name;  // without the leading slash
  std::string sha256;
  std::uint64_t size = 0;
  std::string signer;
  long long added = 0;
};

struct PublishedIcon {
  std::string locale;
  std::string file_name;  // without the leading slash
  std::string sha256;
  std::uint64_t size = 0;
};

struct PublishedApp {
  std::string appid;
  std::map<long long, PublishedVersion> versions;
  std::vector<PublishedIcon> icons;
  std::string preferred_signer;
};

struct RepoState {
  bool ok = false;
  bool exists = false;
  std::string error;
  fs::path index_path;
  long long timestamp = 0;
  int metadata_version = 0;
  std::string address;
  std::map<std::string, PublishedApp> apps;
};

// The fdroidserver working directory and the local paths the tool uses.
struct Repo {
  std::string name;
  fs::path base;
  fs::path config = "config.yml";  // relative to base unless absolute
  fs::path metadata = "metadata";
  fs::path repo_dir = "repo";
  fs::path unsigned_dir = "unsigned";
  fs::path index = "repo/index-v2.json";
  fs::path archive = "archive";  // optional
};

struct FdroidConfig {
  bool ok = false;
  fs::path path;
  std::string error;
  std::map<std::string, std::string> values;

  std::string get(const std::string& key) const {
    auto it = values.find(key);
    return it == values.end() ? std::string{} : it->second;
  }
  long long number(const std::string& key, long long def = 0) const;
  std::string keystore_path(const Repo& repo) const;
};

struct Policy {
  // "error" | "warn" | "ignore" for each gate.
  std::string metadata = "error";        // metadata file missing
  std::string metadata_fields = "warn";  // Summary/Description/License/Categories
  std::string signature = "error";       // invalid or unsigned APK
  std::string unsigned_apk = "error";    // "sign" lets fdroid publish sign it
  std::string signer_mismatch = "error"; // new signer differs from published
  std::string downgrade = "error";       // versionCode below current
  std::string duplicate = "error";       // same versionCode, different hash
  std::string debuggable = "error";      // debuggable or testOnly
  std::string file_name = "warn";        // non canonical APK file name
  std::string target_sdk = "warn";       // targetSdk below 23
  std::string metadata_build = "warn";   // no matching Builds entry
  bool allow_replace = false;            // replace same versionCode
  bool create_metadata = false;          // generate a skeleton when missing
  bool auto_icon = true;                 // extract launcher icon when missing
  bool refresh_icon = false;             // replace an existing metadata icon with the APK icon
};

// Options passed to `fdroid update` during a publish.
struct UpdateConfig {
  bool rename_apks = false;               // --rename-apks
  bool use_date_from_apk = false;         // --use-date-from-apk
  bool pretty = false;                    // --pretty
  bool clean = false;                     // --clean
  bool resize_icons = false;              // run `fdroid update --icons` first
  bool allow_disabled_algorithms = false; // --allow-disabled-algorithms
  bool delete_unknown = false;            // --delete-unknown (destructive)
};

struct UiConfig {
  std::string detail = "normal";  // summary | normal | full
  int unchanged_fold = 15;
  std::string language = "auto";
  bool show_unchanged = true;
};

struct WebConfig {
  std::string listen = "127.0.0.1:8080";
  int max_upload_mb = 256;
  int max_upload_files = 64;
};

struct Config {
  int version = 1;
  std::string default_repo;
  std::vector<Repo> repos;
  fs::path artifacts;
  int scan_depth = 3;
  Policy policy;
  UpdateConfig update;
  UiConfig ui;
  WebConfig web;
};

enum class Change { Unchanged, Added, Modified, Deleted };

struct ChangeNode {
  enum class Kind { Repo, App, Version, File, Metadata, Index };
  Kind kind = Kind::File;
  std::string name;
  std::string meta;
  Change change = Change::Unchanged;
  std::vector<ChangeNode> children;
};

struct DiffTree {
  std::vector<ChangeNode> roots;
  int added = 0;
  int modified = 0;
  int unchanged = 0;
  bool has_changes() const { return added + modified > 0; }
};

struct Command {
  std::vector<std::string> argv;
  std::string display;
  bool destructive = false;
  std::map<std::string, std::string> env;
};

struct CommandResult {
  std::vector<std::string> argv;
  int exit_code = -1;
  std::string output;
  bool skipped = false;
};

}  // namespace frt
