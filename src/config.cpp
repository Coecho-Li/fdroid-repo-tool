#include "config.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <set>
#include <sstream>

#include <toml++/toml.hpp>

#include "i18n.hpp"

namespace frt {
namespace {

std::string env(const char* name) {
  const char* v = std::getenv(name);
  return v ? std::string(v) : std::string{};
}

std::string str(const toml::table& t, std::string_view k, std::string def = {}) {
  if (auto v = t[k].value<std::string>()) return *v;
  return def;
}

bool boolean(const toml::table& t, std::string_view k, bool def) {
  if (auto v = t[k].value<bool>()) return *v;
  return def;
}

int integer(const toml::table& t, std::string_view k, int def) {
  if (auto v = t[k].value<int64_t>()) return static_cast<int>(*v);
  return def;
}

std::string quote(const std::string& s) {
  std::string out = "\"";
  for (char c : s) {
    switch (c) {
      case '\\': out += "\\\\"; break;
      case '"': out += "\\\""; break;
      case '\n': out += "\\n"; break;
      case '\t': out += "\\t"; break;
      default: out.push_back(c);
    }
  }
  out += '"';
  return out;
}

Repo repo_from_table(const toml::table& t) {
  Repo r;
  r.name = str(t, "name");
  r.base = expand_user(str(t, "base"));
  r.config = expand_user(str(t, "config", "config.yml"));
  r.metadata = expand_user(str(t, "metadata", "metadata"));
  r.repo_dir = expand_user(str(t, "repo_dir", "repo"));
  r.unsigned_dir = expand_user(str(t, "unsigned_dir", "unsigned"));
  {
    // Default the index to <repo_dir>/index-v2.json so a custom repo_dir does
    // not silently point the gate at the wrong index.
    std::string index = str(t, "index");
    r.index = index.empty() ? (r.repo_dir / "index-v2.json") : expand_user(index);
  }
  r.archive = expand_user(str(t, "archive", "archive"));
  if (r.name.empty() && !r.base.empty()) r.name = r.base.filename().string();
  return r;
}

}  // namespace

fs::path expand_user(const std::string& p) {
  if (p.empty()) return {};
  if (p[0] == '~' && (p.size() == 1 || p[1] == '/')) {
    std::string home = env("HOME");
    if (home.empty()) return fs::path(p);
    return fs::path(home + p.substr(1));
  }
  return fs::path(p);
}

fs::path default_config_path() {
  std::string xdg = env("XDG_CONFIG_HOME");
  fs::path base = xdg.empty() ? expand_user("~/.config") : fs::path(xdg);
  return base / "fdroid-repo-tool" / "config.toml";
}

std::vector<fs::path> config_candidates() {
  std::vector<fs::path> out;
  if (auto e = env("FRT_CONFIG"); !e.empty()) out.push_back(expand_user(e));
  std::error_code ec;
  fs::path cwd = fs::current_path(ec);
  if (!ec) {
    for (const char* name : {"fdroid-repo.toml", "fdroid-repo-tool.toml", ".fdroid-repo.toml"}) {
      out.push_back(cwd / name);
    }
  }
  out.push_back(default_config_path());
  return out;
}

fs::path repo_config_path(const Repo& repo) {
  return repo.config.is_absolute() ? repo.config : repo.base / repo.config;
}
fs::path repo_metadata_dir(const Repo& repo) {
  return repo.metadata.is_absolute() ? repo.metadata : repo.base / repo.metadata;
}
fs::path repo_dir_path(const Repo& repo) {
  return repo.repo_dir.is_absolute() ? repo.repo_dir : repo.base / repo.repo_dir;
}
fs::path repo_index_path(const Repo& repo) {
  return repo.index.is_absolute() ? repo.index : repo.base / repo.index;
}
fs::path repo_unsigned_path(const Repo& repo) {
  return repo.unsigned_dir.is_absolute() ? repo.unsigned_dir : repo.base / repo.unsigned_dir;
}

Config default_config() {
  Config c;
  std::error_code ec;
  c.artifacts = fs::current_path(ec);
  c.ui.language = "auto";
  return c;
}

ConfigLoad load_config(const fs::path& explicit_path) {
  ConfigLoad r;
  r.cfg = default_config();
  std::vector<fs::path> candidates;
  if (!explicit_path.empty()) candidates.push_back(explicit_path);
  else candidates = config_candidates();

  for (const auto& p : candidates) {
    std::error_code ec;
    if (!fs::exists(p, ec)) continue;
    r.path = p;
    r.exists = true;
    break;
  }
  if (!r.exists) {
    r.path = explicit_path.empty() ? default_config_path() : explicit_path;
    return r;
  }

  try {
    toml::table parsed = toml::parse_file(r.path.string());
    const toml::table& t = parsed;
    Config c = default_config();
    c.version = integer(t, "version", 1);
    c.default_repo = str(t, "default_repo");

    if (const toml::table* paths = t["paths"].as_table()) {
      if (auto a = (*paths)["artifacts"].value<std::string>()) c.artifacts = expand_user(*a);
      if (auto d = (*paths)["scan_depth"].value<int64_t>())
        c.scan_depth = std::max(0, static_cast<int>(*d));
    }

    if (const toml::table* pol = t["policy"].as_table()) {
      c.policy.metadata = str(*pol, "metadata", c.policy.metadata);
      c.policy.metadata_fields = str(*pol, "metadata_fields", c.policy.metadata_fields);
      c.policy.signature = str(*pol, "signature", c.policy.signature);
      c.policy.unsigned_apk = str(*pol, "unsigned_apk", c.policy.unsigned_apk);
      c.policy.signer_mismatch = str(*pol, "signer_mismatch", c.policy.signer_mismatch);
      c.policy.downgrade = str(*pol, "downgrade", c.policy.downgrade);
      c.policy.duplicate = str(*pol, "duplicate", c.policy.duplicate);
      c.policy.debuggable = str(*pol, "debuggable", c.policy.debuggable);
      c.policy.file_name = str(*pol, "file_name", c.policy.file_name);
      c.policy.target_sdk = str(*pol, "target_sdk", c.policy.target_sdk);
      c.policy.metadata_build = str(*pol, "metadata_build", c.policy.metadata_build);
      c.policy.allow_replace = boolean(*pol, "allow_replace", c.policy.allow_replace);
      c.policy.create_metadata = boolean(*pol, "create_metadata", c.policy.create_metadata);
      c.policy.auto_icon = boolean(*pol, "auto_icon", c.policy.auto_icon);
      c.policy.refresh_icon = boolean(*pol, "refresh_icon", c.policy.refresh_icon);
    }

    if (const toml::table* upd = t["update"].as_table()) {
      c.update.rename_apks = boolean(*upd, "rename_apks", c.update.rename_apks);
      c.update.use_date_from_apk =
          boolean(*upd, "use_date_from_apk", c.update.use_date_from_apk);
      c.update.pretty = boolean(*upd, "pretty", c.update.pretty);
      c.update.clean = boolean(*upd, "clean", c.update.clean);
      c.update.resize_icons = boolean(*upd, "resize_icons", c.update.resize_icons);
      c.update.allow_disabled_algorithms =
          boolean(*upd, "allow_disabled_algorithms", c.update.allow_disabled_algorithms);
      c.update.delete_unknown = boolean(*upd, "delete_unknown", c.update.delete_unknown);
    }

    if (const toml::table* web = t["web"].as_table()) {
      c.web.listen = str(*web, "listen", c.web.listen);
      c.web.max_upload_mb = std::max(1, integer(*web, "max_upload_mb", c.web.max_upload_mb));
      c.web.max_upload_files =
          std::max(1, integer(*web, "max_upload_files", c.web.max_upload_files));
    }

    if (const toml::table* ui = t["ui"].as_table()) {
      c.ui.detail = str(*ui, "detail", c.ui.detail);
      c.ui.unchanged_fold = integer(*ui, "unchanged_fold", c.ui.unchanged_fold);
      c.ui.language = str(*ui, "language", c.ui.language);
      c.ui.show_unchanged = boolean(*ui, "show_unchanged", c.ui.show_unchanged);
    }

    if (const toml::array* repos = t["repo"].as_array()) {
      for (auto&& node : *repos) {
        if (const toml::table* rt = node.as_table()) c.repos.push_back(repo_from_table(*rt));
      }
    }
    if (c.repos.empty()) {
      // Accept a single [repo] table too; this keeps small configs readable.
      if (const toml::table* rt = t["repo"].as_table()) c.repos.push_back(repo_from_table(*rt));
    }

    r.cfg = std::move(c);
    r.ok = true;
    return r;
  } catch (const toml::parse_error& e) {
    std::ostringstream os;
    os << e.description() << " (" << trf("common.line", e.source().begin.line) << ")";
    r.error = os.str();
    return r;
  } catch (const std::exception& e) {
    r.error = e.what();
    return r;
  }
}

bool save_config(const Config& cfg, const fs::path& path, std::string* err) {
  std::error_code ec;
  if (!path.parent_path().empty()) {
    fs::create_directories(path.parent_path(), ec);
    if (ec) {
      if (err) *err = trf("err.cannot_write", path.parent_path().string(), ec.message());
      return false;
    }
  }
  fs::path tmp = path;
  tmp += ".tmp";
  {
    std::ofstream out(tmp, std::ios::trunc);
    if (!out) {
      if (err) *err = trf("err.cannot_write", tmp.string(), std::strerror(errno));
      return false;
    }
    out << config_to_string(cfg);
    out.flush();
    if (!out) {
      if (err) *err = trf("err.cannot_write", tmp.string(), "write failed");
      return false;
    }
  }
  fs::rename(tmp, path, ec);
  if (ec) {
    fs::remove(tmp);
    if (err) *err = trf("err.cannot_write", path.string(), ec.message());
    return false;
  }
  return true;
}

bool validate_config(const Config& cfg, std::vector<std::string>* errs) {
  std::vector<std::string> local;
  if (cfg.repos.empty()) local.push_back(tr("config.need_repo"));
  std::set<std::string> names;
  for (const auto& r : cfg.repos) {
    if (r.base.empty()) local.push_back(trf("config.need_field", tr("field.base")));
    if (r.name.empty()) {
      local.push_back(trf("config.need_field", tr("field.name")));
    } else if (!names.insert(r.name).second) {
      local.push_back(trf("config.repo_duplicate", r.name));
    }
  }
  if (errs) *errs = local;
  return local.empty();
}

std::string config_to_string(const Config& cfg) {
  std::ostringstream os;
  os << "# fdroid-repo-tool configuration\n";
  os << "# generated/updated by the tool; hand editing is fine\n\n";
  os << "version = " << cfg.version << "\n";
  if (!cfg.default_repo.empty()) os << "default_repo = " << quote(cfg.default_repo) << "\n";
  os << "\n[paths]\n";
  os << "artifacts = " << quote(cfg.artifacts.string()) << "\n";
  os << "scan_depth = " << cfg.scan_depth << "\n";
  os << "\n[policy]\n";
  os << "metadata = " << quote(cfg.policy.metadata) << "\n";
  os << "metadata_fields = " << quote(cfg.policy.metadata_fields) << "\n";
  os << "signature = " << quote(cfg.policy.signature) << "\n";
  os << "unsigned_apk = " << quote(cfg.policy.unsigned_apk) << "\n";
  os << "signer_mismatch = " << quote(cfg.policy.signer_mismatch) << "\n";
  os << "downgrade = " << quote(cfg.policy.downgrade) << "\n";
  os << "duplicate = " << quote(cfg.policy.duplicate) << "\n";
  os << "debuggable = " << quote(cfg.policy.debuggable) << "\n";
  os << "file_name = " << quote(cfg.policy.file_name) << "\n";
  os << "target_sdk = " << quote(cfg.policy.target_sdk) << "\n";
  os << "metadata_build = " << quote(cfg.policy.metadata_build) << "\n";
  os << "allow_replace = " << (cfg.policy.allow_replace ? "true" : "false") << "\n";
  os << "create_metadata = " << (cfg.policy.create_metadata ? "true" : "false") << "\n";
  os << "auto_icon = " << (cfg.policy.auto_icon ? "true" : "false") << "\n";
  os << "refresh_icon = " << (cfg.policy.refresh_icon ? "true" : "false") << "\n";
  os << "\n[update]\n";
  os << "rename_apks = " << (cfg.update.rename_apks ? "true" : "false") << "\n";
  os << "use_date_from_apk = " << (cfg.update.use_date_from_apk ? "true" : "false") << "\n";
  os << "pretty = " << (cfg.update.pretty ? "true" : "false") << "\n";
  os << "clean = " << (cfg.update.clean ? "true" : "false") << "\n";
  os << "resize_icons = " << (cfg.update.resize_icons ? "true" : "false") << "\n";
  os << "allow_disabled_algorithms = "
     << (cfg.update.allow_disabled_algorithms ? "true" : "false") << "\n";
  os << "delete_unknown = " << (cfg.update.delete_unknown ? "true" : "false") << "\n";
  os << "\n[ui]\n";
  os << "detail = " << quote(cfg.ui.detail) << "\n";
  os << "unchanged_fold = " << cfg.ui.unchanged_fold << "\n";
  os << "language = " << quote(cfg.ui.language) << "\n";
  os << "show_unchanged = " << (cfg.ui.show_unchanged ? "true" : "false") << "\n";

  os << "\n[web]\n";
  os << "listen = " << quote(cfg.web.listen) << "\n";
  os << "max_upload_mb = " << cfg.web.max_upload_mb << "\n";
  os << "max_upload_files = " << cfg.web.max_upload_files << "\n";

  for (const auto& r : cfg.repos) {
    os << "\n[[repo]]\n";
    os << "name = " << quote(r.name) << "\n";
    os << "base = " << quote(r.base.string()) << "\n";
    if (r.config != fs::path("config.yml")) os << "config = " << quote(r.config.string()) << "\n";
    if (r.metadata != fs::path("metadata")) os << "metadata = " << quote(r.metadata.string()) << "\n";
    if (r.repo_dir != fs::path("repo")) os << "repo_dir = " << quote(r.repo_dir.string()) << "\n";
    if (r.unsigned_dir != fs::path("unsigned"))
      os << "unsigned_dir = " << quote(r.unsigned_dir.string()) << "\n";
    if (r.index != fs::path("repo/index-v2.json"))
      os << "index = " << quote(r.index.string()) << "\n";
    if (r.archive != fs::path("archive")) os << "archive = " << quote(r.archive.string()) << "\n";
  }
  return os.str();
}

Repo* find_repo(Config& cfg, const std::string& name) {
  for (auto& r : cfg.repos) {
    if (r.name == name) return &r;
  }
  return nullptr;
}
const Repo* find_repo(const Config& cfg, const std::string& name) {
  for (const auto& r : cfg.repos) {
    if (r.name == name) return &r;
  }
  return nullptr;
}

fs::path default_state_path() {
  if (auto e = env("FRT_STATE"); !e.empty()) return expand_user(e);
  std::string xdg = env("XDG_CACHE_HOME");
  fs::path base = xdg.empty() ? expand_user("~/.cache") : fs::path(xdg);
  return base / "fdroid-repo-tool" / "state.toml";
}

UiState load_state(const fs::path& path) {
  UiState st;
  std::error_code ec;
  if (path.empty() || !fs::exists(path, ec)) return st;
  try {
    toml::table t = toml::parse_file(path.string());
    if (auto v = t["repo"].value<std::string>()) st.repo = *v;
    if (auto v = t["tab"].value<int64_t>()) st.tab = static_cast<int>(*v);
    if (auto v = t["show_unchanged"].value<bool>()) st.show_unchanged = *v;
  } catch (const toml::parse_error&) {
  }
  return st;
}

bool save_state(const UiState& st, const fs::path& path, std::string* err) {
  if (path.empty()) {
    if (err) *err = "state path is empty";
    return false;
  }
  std::error_code ec;
  if (!path.parent_path().empty()) {
    fs::create_directories(path.parent_path(), ec);
    if (ec) {
      if (err) *err = trf("err.cannot_write", path.parent_path().string(), ec.message());
      return false;
    }
  }
  std::ostringstream os;
  os << "# fdroid-repo-tool UI state cache; safe to delete\n";
  os << "repo = " << quote(st.repo) << "\n";
  os << "tab = " << st.tab << "\n";
  os << "show_unchanged = " << (st.show_unchanged ? "true" : "false") << "\n";
  fs::path tmp = path;
  tmp += ".tmp";
  {
    std::ofstream out(tmp, std::ios::trunc);
    if (!out) {
      if (err) *err = trf("err.cannot_write", tmp.string(), std::strerror(errno));
      return false;
    }
    out << os.str();
    out.flush();
    if (!out) {
      if (err) *err = trf("err.cannot_write", tmp.string(), "write failed");
      return false;
    }
  }
  fs::rename(tmp, path, ec);
  if (ec) {
    fs::remove(tmp);
    if (err) *err = trf("err.cannot_write", path.string(), ec.message());
    return false;
  }
  return true;
}

}  // namespace frt
