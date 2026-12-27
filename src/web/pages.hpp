#pragma once

#include <string>
#include <vector>

#include "model.hpp"

namespace frt::web {

struct AppRow {
  std::string appid;
  std::string name;
  std::string version_name;
  std::string status;      // localized "new"/"update"/...
  std::string apk_path;    // newest APK, empty when none is readable
  std::string apk_size;
  long long version_code = 0;
  bool has_metadata = false;
  bool apk_ok = false;
};

struct PublishedRow {
  std::string appid;
  std::string name;
  long long latest_version_code = 0;
  std::size_t versions = 0;
  std::string signer;
};

struct HomeView {
  std::string repo_name;
  std::string artifacts;
  std::vector<AppRow> apps;
  std::vector<PublishedRow> published;
  std::string notice;
  std::string error;
};

struct FormFields {
  std::string name;
  std::string summary;
  std::string description;
  std::string license;
  std::string categories;
  std::string source_code;
  std::string issue_tracker;
  std::string website;
  std::string author_name;
};

struct NewView {
  bool chooser = false;
  std::vector<AppRow> choices;
  std::string appid;
  std::string version_name;
  std::string apk_path;
  long long version_code = 0;
  FormFields fields;
  std::vector<std::string> errors;
};

struct VersionRow {
  long long version_code = 0;
  std::string version_name;
  std::string size;
  std::string signer;
  std::string apk_path;
  bool published = false;
};

struct AppView {
  std::string appid;
  FormFields fields;
  std::string newest_apk;
  std::vector<VersionRow> versions;
  std::vector<VersionRow> published_versions;
  std::string notice;
  std::string error;
  std::vector<std::string> errors;
};

struct PreviewApk {
  std::string appid;
  std::string version_name;
  std::string apk_path;
  std::string size;
  long long version_code = 0;
};

struct PreviewView {
  std::string id;          // legacy appid label
  std::string preview_id;
  std::string upload_id;
  std::string back_url;
  std::string back_label;
  std::vector<PreviewApk> apks;
  std::string diff;
  std::vector<Issue> issues;
  std::vector<Issue> preflight;
  std::vector<std::string> plan;
  std::vector<std::string> warnings;
  int blocks = 0;
  int warns = 0;
  int oks = 0;
  bool blocked = false;
  bool needs_ack = false;
  bool replace = false;
  bool allow_replace = false;
  std::string confirm_text;
  std::string notice;
  std::string error;
};

struct JobView {
  std::string id;
  std::string kind;
  std::string appid;
  std::string upload_id;
  bool running = false;
  bool ok = false;
  bool rolled_back = false;
  std::string error;
  std::string log;
  std::vector<Issue> verify;
  bool created_populated = false;
  long long created = 0;
};

struct JobRow {
  std::string id;
  std::string kind;
  std::string appid;
  std::string upload_id;
  std::string state;
  long long created = 0;
};

struct JobsView {
  std::vector<JobRow> jobs;
};

struct SourceRow {
  std::string appid;
  std::string name;
  std::string key;  // appid:versionCode
  long long version_code = 0;
  std::string version_name;
  std::string size;
  std::string signer;
  std::string status;
  bool has_metadata = false;
  bool apk_ok = false;
  std::string error;
};

struct SourcesView {
  std::string artifacts;
  std::vector<SourceRow> rows;
  std::string notice;
  std::string error;
};

struct IssuesPageView {
  std::string title;
  std::string intro;
  std::vector<Issue> issues;
  int blocks = 0;
  int warns = 0;
  int oks = 0;
  std::string error;
};

struct RepoRow {
  std::string appid;
  std::string name;
  long long latest_version_code = 0;
  std::string latest_version_name;
  std::size_t versions = 0;
  std::string signer;
  std::size_t icons = 0;
};

struct RepoView {
  std::string repo_name;
  std::string base;
  std::string artifacts;
  std::vector<RepoRow> apps;
  std::string error;
};

struct UploadRow {
  std::string id;
  std::string created;
  std::string status;
  std::string error;
  std::uint64_t bytes = 0;
  std::size_t files = 0;
  std::size_t apks = 0;
};

struct UploadsView {
  std::vector<UploadRow> uploads;
  int max_upload_mb = 256;
  int max_upload_files = 64;
  std::string notice;
  std::string error;
};

struct UploadFileRow {
  std::string name;
  std::string size;
  std::string appid;
  long long version_code = 0;
  std::string version_name;
  std::string error;
};

struct UploadApkRow {
  std::string key;  // appid:versionCode
  std::string appid;
  std::string name;
  long long version_code = 0;
  std::string version_name;
  std::string size;
  std::string signer;
  bool ok = false;
  std::string error;
};

struct UploadDetailView {
  std::string id;
  std::string status;
  std::string error;
  std::string notice;
  std::uint64_t bytes = 0;
  std::vector<UploadFileRow> files;
  std::vector<UploadApkRow> apks;
};

struct SettingsView {
  std::string config_path;
  std::string notice;
  std::string error;
  std::string output;
  Config cfg;
  std::string repo_name;
  std::string repo_base;
  std::string repo_config;
  std::string repo_metadata;
  std::string repo_dir;
  std::string repo_unsigned;
  std::string repo_index;
  std::string repo_archive;
  bool repo_exists = false;
  bool conf_ok = false;
  std::string conf_error;
  std::string repo_url;
  std::string keyalias;
  std::string keystore;
  bool keystore_exists = false;
  bool keystore_readable = false;
  std::string keystore_mode;
  bool keystore_perm_loose = false;
  std::string repo_pubkey;
  bool can_create_key = false;
};

std::string page_home(const HomeView& view);
std::string page_new(const NewView& view);
std::string page_app(const AppView& view);
std::string page_sources(const SourcesView& view);
std::string page_preview(const PreviewView& view);
std::string page_job(const JobView& view);
std::string page_jobs(const JobsView& view);
std::string page_issues(const IssuesPageView& view);
std::string page_repo(const RepoView& view);
std::string page_uploads(const UploadsView& view);
std::string page_upload(const UploadDetailView& view);
std::string page_settings(const SettingsView& view);
std::string page_message(const std::string& title, const std::string& body);

}  // namespace frt::web
