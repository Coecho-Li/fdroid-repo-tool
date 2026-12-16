#pragma once

#include <string>
#include <vector>

#include "model.hpp"

namespace frt {

struct ConfigLoad {
  Config cfg;
  fs::path path;
  bool exists = false;
  bool ok = false;
  std::string error;
};

fs::path expand_user(const std::string& p);
fs::path default_config_path();
std::vector<fs::path> config_candidates();
fs::path repo_config_path(const Repo& repo);
fs::path repo_metadata_dir(const Repo& repo);
fs::path repo_dir_path(const Repo& repo);
fs::path repo_index_path(const Repo& repo);
fs::path repo_unsigned_path(const Repo& repo);

Config default_config();
ConfigLoad load_config(const fs::path& explicit_path = {});
bool save_config(const Config& cfg, const fs::path& path, std::string* err);
bool validate_config(const Config& cfg, std::vector<std::string>* errs);
std::string config_to_string(const Config& cfg);

Repo* find_repo(Config& cfg, const std::string& name);
const Repo* find_repo(const Config& cfg, const std::string& name);

struct UiState {
  std::string repo;
  bool show_unchanged = false;
  int tab = 0;
};
fs::path default_state_path();
UiState load_state(const fs::path& path);
bool save_state(const UiState& st, const fs::path& path, std::string* err);

}  // namespace frt
