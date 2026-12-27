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
  std::string id;
  std::vector<PreviewApk> apks;
  std::string diff;
  std::vector<Issue> issues;
  std::vector<Issue> preflight;
  std::vector<std::string> plan;
  int blocks = 0;
  int warns = 0;
  int oks = 0;
  bool blocked = false;
  std::string notice;
  std::string error;
};

struct JobView {
  std::string id;
  bool running = false;
  bool ok = false;
  bool rolled_back = false;
  std::string error;
  std::string log;
  std::vector<Issue> verify;
};

std::string page_home(const HomeView& view);
std::string page_new(const NewView& view);
std::string page_app(const AppView& view);
std::string page_preview(const PreviewView& view);
std::string page_job(const JobView& view);
std::string page_message(const std::string& title, const std::string& body);

}  // namespace frt::web
