#include "publish.hpp"

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <cstdlib>
#include <fstream>
#include <set>
#include <sstream>

#include "apk.hpp"
#include "checks.hpp"
#include "config.hpp"
#include "exec.hpp"
#include "i18n.hpp"
#include "icons.hpp"
#include "json.hpp"
#include "repo_state.hpp"
#include "yaml.hpp"

namespace frt {
namespace {

std::string env_value(const char* name) {
  const char* v = std::getenv(name);
  return v ? std::string(v) : std::string{};
}

bool is_dir(const fs::path& p) {
  std::error_code ec;
  return fs::is_directory(p, ec);
}

bool ensure_dir(const fs::path& p, std::string* error) {
  std::error_code ec;
  fs::create_directories(p, ec);
  if (ec) {
    if (error) *error = trf("err.mkdir", p.string(), ec.message());
    return false;
  }
  if (::access(p.c_str(), W_OK) != 0) {
    if (error) *error = trf("err.not_writable", p.string());
    return false;
  }
  return true;
}

std::uint64_t free_bytes(const fs::path& p) {
  std::error_code ec;
  auto sp = fs::space(p, ec);
  if (ec) return 0;
  return static_cast<std::uint64_t>(sp.available);
}

Issue issue(Severity sev, std::string code, std::string msg, std::string detail = {},
            fs::path file = {}) {
  Issue i;
  i.sev = sev;
  i.code = std::move(code);
  i.msg = std::move(msg);
  i.detail = std::move(detail);
  i.file = std::move(file);
  return i;
}

std::vector<fs::path> repo_apk_files(const fs::path& repo_dir) {
  std::vector<fs::path> out;
  std::error_code ec;
  for (auto& e : fs::directory_iterator(repo_dir, fs::directory_options::skip_permission_denied,
                                         ec)) {
    if (!e.is_regular_file(ec)) continue;
    const std::string name = e.path().filename().string();
    if (name.size() > 4 && name.compare(name.size() - 4, 4, ".apk") == 0) {
      out.push_back(e.path());
    }
  }
  std::sort(out.begin(), out.end());
  return out;
}

std::string sanitize_name(std::string s) {
  for (char& c : s) {
    if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == '.')) {
      c = '_';
    }
  }
  if (s.empty()) s = "repo";
  return s;
}

bool copy_file_verified(const fs::path& src, const fs::path& dst, const std::string& want_sha,
                        std::string* error) {
  std::error_code ec;
  fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
  if (ec) {
    if (error) *error = trf("stage.copy_failed", src.string(), dst.string(), ec.message());
    return false;
  }
  if (!want_sha.empty()) {
    std::string got = sha256_file(dst);
    if (got != want_sha) {
      fs::remove(dst, ec);
      if (error) {
        *error = trf("publish.copy_mismatch", dst.filename().string(), want_sha, got);
      }
      return false;
    }
  }
  return true;
}

struct Backup {
  fs::path dir;
  std::vector<std::string> index_files;   // names restored on rollback
  std::vector<std::string> absent_index;  // names removed on rollback
  bool diff_exists = false;               // repo/diff was snapshotted
  bool icons_snapshot = false;            // repo/icons* directories are snapshotted
  std::vector<std::string> icon_dirs;     // names under repo/ restored on rollback
  bool apks_snapshot = false;             // repo root APK/OBB files are snapshotted
  std::vector<std::string> apk_files;     // root file names restored on rollback
  std::vector<std::pair<fs::path, fs::path>> overwritten;  // backup, original
  std::vector<fs::path> created;
  bool active = false;
};

std::int64_t now_stamp() {
  return std::chrono::system_clock::now().time_since_epoch().count();
}

bool copy_tree(const fs::path& src, const fs::path& dst) {
  std::error_code ec;
  fs::create_directories(dst.parent_path(), ec);
  ec.clear();
  fs::copy(src, dst, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
  return !ec;
}

const char* const kIndexArtifacts[] = {
    "index-v2.json", "index-v1.json", "index-v1.jar", "index.jar", "index.xml",
    "index-v2.json.asc", "index-v1.json.asc", "entry.json", "entry.jar",
    "index_unsigned.jar", "signer-index.jar", "signer-index.json",
    "index.html", "index.css", "index.png"};

std::vector<std::string> list_icon_dirs(const fs::path& repo_dir) {
  std::vector<std::string> names;
  std::error_code ec;
  for (auto& e : fs::directory_iterator(repo_dir, fs::directory_options::skip_permission_denied,
                                         ec)) {
    if (!e.is_directory(ec)) continue;
    const std::string name = e.path().filename().string();
    if (name.rfind("icons", 0) == 0) names.push_back(name);
  }
  std::sort(names.begin(), names.end());
  return names;
}

bool ends_with(const std::string& s, const std::string& suffix) {
  return s.size() >= suffix.size() &&
         s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

bool backup_root_file(const fs::path& src, const fs::path& dst) {
  std::error_code ec;
  fs::create_directories(dst.parent_path(), ec);
  if (ec) return false;
  fs::create_hard_link(src, dst, ec);
  if (ec) {
    ec.clear();
    fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
  }
  return !ec;
}

Backup make_backup(const Repo& repo, bool snapshot_icons = false, bool snapshot_apks = false) {
  Backup b;
  b.dir = default_cache_root() / "backups" / sanitize_name(repo.name.empty() ? "repo" : repo.name) /
          std::to_string(now_stamp());
  std::error_code ec;
  fs::create_directories(b.dir, ec);
  if (ec) return b;

  fs::path repo_dir = repo_dir_path(repo);
  for (const char* name : kIndexArtifacts) {
    fs::path p = repo_dir / name;
    if (!fs::exists(p, ec)) {
      b.absent_index.emplace_back(name);
      continue;
    }
    fs::path dst = b.dir / name;
    fs::copy_file(p, dst, fs::copy_options::overwrite_existing, ec);
    if (ec) {
      b.active = false;
      return b;
    }
    b.index_files.emplace_back(name);
  }
  ec.clear();
  fs::path diff_dir = repo_dir / "diff";
  if (fs::is_directory(diff_dir, ec)) {
    if (!copy_tree(diff_dir, b.dir / "diff")) {
      b.active = false;
      return b;
    }
    b.diff_exists = true;
  }
  if (snapshot_icons) {
    b.icons_snapshot = true;
    for (const auto& name : list_icon_dirs(repo_dir)) {
      if (!copy_tree(repo_dir / name, b.dir / "repo-icons" / name)) {
        b.active = false;
        return b;
      }
      b.icon_dirs.push_back(name);
    }
  }
  if (snapshot_apks) {
    b.apks_snapshot = true;
    std::vector<std::string> names;
    std::error_code fec;
    for (auto& e : fs::directory_iterator(repo_dir, fs::directory_options::skip_permission_denied,
                                           fec)) {
      if (!e.is_regular_file(fec)) continue;
      const std::string name = e.path().filename().string();
      if (ends_with(name, ".apk") || ends_with(name, ".obb") ||
          ends_with(name, ".apk.asc") || ends_with(name, ".apk.idsig") ||
          ends_with(name, ".apk.log.gz")) {
        names.push_back(name);
      }
    }
    std::sort(names.begin(), names.end());
    for (const auto& name : names) {
      if (!backup_root_file(repo_dir / name, b.dir / "repo-root" / name)) {
        b.active = false;
        return b;
      }
      b.apk_files.push_back(name);
    }
  }
  b.active = true;
  return b;
}

void prune_backups(const fs::path& repo_root) {
  std::error_code ec;
  std::vector<std::pair<fs::file_time_type, fs::path>> dirs;
  for (auto& e : fs::directory_iterator(repo_root, fs::directory_options::skip_permission_denied, ec)) {
    if (!e.is_directory(ec)) continue;
    auto t = fs::last_write_time(e.path(), ec);
    if (!ec) dirs.push_back({t, e.path()});
  }
  std::sort(dirs.begin(), dirs.end(),
            [](const auto& a, const auto& b) { return a.first > b.first; });
  for (std::size_t i = 10; i < dirs.size(); ++i) fs::remove_all(dirs[i].second, ec);
}

bool rollback(const Backup& b, const Repo& repo, std::string* error) {
  std::error_code ec;
  std::string first_error;
  auto remember = [&](const fs::path& p) {
    if (first_error.empty()) first_error = p.string();
  };
  fs::path repo_dir = repo_dir_path(repo);
  for (const auto& dst : b.created) {
    fs::remove(dst, ec);
    if (ec) remember(dst);
    ec.clear();
  }
  for (const auto& [backup, original] : b.overwritten) {
    fs::copy_file(backup, original, fs::copy_options::overwrite_existing, ec);
    if (ec) remember(original);
    ec.clear();
  }
  for (const auto& name : b.absent_index) {
    fs::remove(repo_dir / name, ec);
    if (ec) remember(repo_dir / name);
    ec.clear();
  }
  for (const auto& name : b.index_files) {
    fs::copy_file(b.dir / name, repo_dir / name, fs::copy_options::overwrite_existing, ec);
    if (ec) remember(repo_dir / name);
    ec.clear();
  }
  fs::path diff_dir = repo_dir / "diff";
  fs::remove_all(diff_dir, ec);
  if (ec) remember(diff_dir);
  ec.clear();
  if (b.diff_exists) {
    fs::create_directories(diff_dir, ec);
    if (ec) remember(diff_dir);
    ec.clear();
    if (!copy_tree(b.dir / "diff", diff_dir)) remember(diff_dir);
  }
  if (b.icons_snapshot) {
    for (const auto& name : list_icon_dirs(repo_dir)) {
      fs::remove_all(repo_dir / name, ec);
      if (ec) {
        remember(repo_dir / name);
        ec.clear();
      }
    }
    for (const auto& name : b.icon_dirs) {
      if (!copy_tree(b.dir / "repo-icons" / name, repo_dir / name)) remember(repo_dir / name);
    }
  }
  if (b.apks_snapshot) {
    std::error_code fec;
    std::vector<fs::path> remove_now;
    for (auto& e : fs::directory_iterator(repo_dir, fs::directory_options::skip_permission_denied,
                                           fec)) {
      if (!e.is_regular_file(fec)) continue;
      const std::string name = e.path().filename().string();
      if (ends_with(name, ".apk") || ends_with(name, ".obb") ||
          ends_with(name, ".apk.asc") || ends_with(name, ".apk.idsig") ||
          ends_with(name, ".apk.log.gz")) {
        remove_now.push_back(e.path());
      }
    }
    for (const auto& p : remove_now) {
      fs::remove(p, ec);
      if (ec) {
        remember(p);
        ec.clear();
      }
    }
    for (const auto& name : b.apk_files) {
      fs::path src = b.dir / "repo-root" / name;
      fs::path dst = repo_dir / name;
      fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
      if (ec) {
        remember(dst);
        ec.clear();
      }
    }
  }
  if (error) *error = first_error;
  return first_error.empty();
}

bool has_keystore_pass(const FdroidConfig& conf) {
  return !conf.get("keystorepass").empty() || !env_value("FDROID_KEY_STORE_PASS").empty();
}

}  // namespace

RepoLock::~RepoLock() {
  if (fd_ >= 0) {
    ::flock(fd_, LOCK_UN);
    ::close(fd_);
  }
}

bool RepoLock::acquire(const fs::path& base, std::string* error) {
  path_ = base / ".fdroid-repo-tool.lock";
  fd_ = ::open(path_.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
  if (fd_ < 0) {
    if (error) *error = trf("err.lock_open", path_.string(), std::strerror(errno));
    return false;
  }
  if (::flock(fd_, LOCK_EX | LOCK_NB) != 0) {
    if (error) *error = trf("err.lock_busy", path_.string());
    ::close(fd_);
    fd_ = -1;
    return false;
  }
  return true;
}

std::vector<Issue> run_preflight(const PreflightInput& in) {
  std::vector<Issue> r;
  const Repo& repo = in.repo;
  const Policy* pol = in.policy;

  auto block = [&](std::string code, std::string msg, std::string detail = {}, fs::path f = {}) {
    r.push_back(issue(Severity::Block, std::move(code), std::move(msg), std::move(detail), std::move(f)));
  };
  auto warn = [&](std::string code, std::string msg, std::string detail = {}, fs::path f = {}) {
    r.push_back(issue(Severity::Warn, std::move(code), std::move(msg), std::move(detail), std::move(f)));
  };
  auto ok = [&](std::string code, std::string msg) {
    r.push_back(issue(Severity::Ok, std::move(code), std::move(msg)));
  };

  if (repo.base.empty()) {
    block("preflight.base", tr("preflight.no_base"));
    return r;
  }
  if (!is_dir(repo.base)) {
    block("preflight.base", trf("preflight.base_missing", repo.base.string()), {}, repo.base);
    return r;
  }
  ok("preflight.base.ok", trf("preflight.base_ok", repo.base.string()));

  // --- external tools -----------------------------------------------------
  for (const char* tool : {"fdroid", "apksigner", "keytool", "jarsigner", "python3", "java"}) {
    if (!has_command(tool)) {
      block("preflight.tool", trf("preflight.tool_missing", tool));
    } else {
      ok("preflight.tool.ok", trf("preflight.tool_ok", tool));
    }
  }
  std::string py_detail;
  if (!python_yaml_ready(&py_detail)) {
    block("preflight.pyyaml", tr("preflight.pyyaml"), py_detail);
  }
  const bool want_icons = pol == nullptr || pol->auto_icon;
  std::string pil_detail;
  if (!python_pil_ready(&pil_detail)) {
    if (want_icons) warn("preflight.pil", tr("preflight.pil_missing"), pil_detail);
  } else {
    ok("preflight.pil.ok", trf("preflight.pil_ok", pil_detail));
  }
  std::string cairosvg_detail;
  if (!python_cairosvg_ready(&cairosvg_detail)) {
    if (want_icons) warn("preflight.cairosvg", tr("preflight.cairosvg_missing"), cairosvg_detail);
  } else {
    ok("preflight.cairosvg.ok", trf("preflight.cairosvg_ok", cairosvg_detail));
  }

  // --- config.yml ---------------------------------------------------------
  if (!in.conf.ok) {
    block("preflight.config", trf("preflight.config_error", in.conf.path.string()), in.conf.error);
    return r;
  }
  ok("preflight.config.ok", trf("preflight.config_ok", in.conf.path.string()));
  if (repo_config_path(repo).lexically_normal() != (repo.base / "config.yml").lexically_normal()) {
    warn("preflight.config_path",
         trf("preflight.config_path", repo_config_path(repo).string(),
             (repo.base / "config.yml").string()));
  }

  const std::string repo_url = in.conf.get("repo_url");
  if (repo_url.empty()) {
    warn("preflight.repo_url", tr("preflight.repo_url_missing"));
  } else if (repo_url.find("MyFirstFDroidRepo") != std::string::npos) {
    warn("preflight.repo_url", trf("preflight.repo_url_default", repo_url), repo_url);
  } else if (repo_url.size() < 5 || repo_url.substr(repo_url.size() - 5) != "/repo") {
    block("preflight.repo_url", trf("preflight.repo_url_bad", repo_url), repo_url);
  } else {
    ok("preflight.repo_url.ok", trf("preflight.repo_url_ok", repo_url));
  }

  for (const char* key : {"repo_name", "repo_description"}) {
    if (in.conf.get(key).empty()) warn("preflight.config_field", trf("preflight.config_field", key));
  }
  if (in.conf.get("repo_keyalias").empty() && in.conf.get("repo_pubkey").empty()) {
    block("preflight.keyalias", tr("preflight.keyalias_missing"));
  }
  if (!in.conf.get("repo_pubkey").empty()) {
    warn("preflight.keyalias", tr("preflight.pubkey_mode"));
  } else if (!has_keystore_pass(in.conf)) {
    block("preflight.keystorepass", tr("preflight.keystorepass_missing"));
  }

  const bool smartcard = in.conf.get("keystore") == "NONE";
  const fs::path keystore = in.conf.keystore_path(repo);
  if (smartcard) {
    warn("preflight.keystore", tr("preflight.smartcard"));
  } else if (keystore.empty()) {
    block("preflight.keystore", tr("preflight.keystore_missing"));
  } else if (!fs::exists(keystore)) {
    block("preflight.keystore", trf("preflight.keystore_missing", keystore.string()), {}, keystore);
    warn("preflight.keystore_hint", trf("preflight.create_key_hint", repo.base.string()));
  } else if (::access(keystore.c_str(), R_OK) != 0) {
    block("preflight.keystore", trf("preflight.keystore_unreadable", keystore.string()), {}, keystore);
  } else {
    struct stat sb;
    if (::stat(keystore.c_str(), &sb) == 0 && (sb.st_mode & (S_IRWXG | S_IRWXO))) {
      warn("preflight.keystore_perm", trf("preflight.keystore_perm", keystore.string()), {}, keystore);
    } else {
      ok("preflight.keystore.ok", trf("preflight.keystore_ok", keystore.string()));
    }
  }

  // --- directories --------------------------------------------------------
  // Preflight is a check: it must not create repository directories.  A
  // missing output dir is only a warning because fdroid update creates it.
  auto check_dir = [&](const fs::path& path, const std::string& code, bool required) {
    std::error_code dec;
    if (fs::is_directory(path, dec)) {
      if (::access(path.c_str(), W_OK) != 0) {
        block(code, trf("err.not_writable", path.string()), {}, path);
      } else {
        ok(code + ".ok", trf("preflight.dir_ok", path.string()));
      }
    } else if (fs::exists(path, dec)) {
      block(code, trf("preflight.not_dir", path.string()), {}, path);
    } else if (required) {
      warn(code, trf("preflight.dir_missing", path.string()), {}, path);
    }
  };
  check_dir(repo_metadata_dir(repo), "preflight.metadata_dir", true);
  check_dir(repo_dir_path(repo), "preflight.repo_dir", false);
  if (pol != nullptr && pol->unsigned_apk == "sign") {
    check_dir(repo_unsigned_path(repo), "preflight.unsigned_dir", true);
  }

  // --- backups ------------------------------------------------------------
  {
    fs::path cache = default_cache_root() / "backups";
    std::string err;
    if (!ensure_dir(cache, &err)) {
      block("preflight.cache", trf("preflight.cache", cache.string()));
    } else {
      ok("preflight.cache.ok", trf("preflight.cache_ok", cache.string()));
    }
  }

  // --- required free space ------------------------------------------------
  std::uint64_t need = 0;
  if (in.apks != nullptr) {
    for (const auto& a : *in.apks) need += a.size;
  }
  need = need + need / 2 + 8 * 1024 * 1024;
  std::uint64_t avail = free_bytes(repo.base);
  if (avail > 0 && avail < need) {
    block("preflight.space", trf("preflight.space", human_size(avail), human_size(need)));
  } else if (avail > 0) {
    ok("preflight.space.ok", trf("preflight.space_ok", human_size(avail)));
  }

  // --- index layout -------------------------------------------------------
  const fs::path index = repo_index_path(repo);
  if (fs::exists(index)) {
    std::error_code ec;
    if (!fs::is_regular_file(index, ec)) {
      block("preflight.index", trf("preflight.index_not_file", index.string()), {}, index);
    } else if (::access(index.c_str(), R_OK) != 0) {
      block("preflight.index", trf("preflight.index_unreadable", index.string()), {}, index);
    }
  }
  return r;
}

PublishPlan build_plan(const PlanInput& in) {
  PublishPlan plan;
  const Repo& repo = in.repo;
  if (in.apks == nullptr || in.apks->empty()) {
    plan.ok = false;
    plan.error = tr("publish.nothing");
    return plan;
  }
  const Policy pol = in.policy ? *in.policy : Policy{};
  fs::path repo_dir = repo_dir_path(repo);

  std::map<std::string, std::string> names;
  std::vector<std::string> unsigned_args;
  std::set<fs::path> removal_set;
  for (const auto& a : *in.apks) {
    if (!a.ok()) {
      plan.ok = false;
      plan.error = trf("publish.unreadable", a.path.filename().string(), a.error);
      return plan;
    }
    std::string name = apk_canonical_name(a.package, a.version_code);
    auto seen = names.find(name);
    if (seen != names.end()) {
      if (seen->second == a.sha256) continue;  // byte-identical copy
      plan.ok = false;
      plan.error = trf("publish.duplicate_target", name);
      return plan;
    }
    names.emplace(name, a.sha256);
    bool needs_sign = a.unsigned_apk();
    bool skip_copy = false;
    if (!needs_sign && !a.sha256.empty()) {
      const fs::path canonical = repo_dir / name;
      std::vector<fs::path> identical;
      // fdroid update scans every top-level .apk in repo/ and --rename-apks
      // may rename any incoming filename to <pkg>_<vc>.apk (or its _<sig>
      // long form).  Compare sizes first, then hashes, so an old file with
      // an arbitrary name cannot collide with the canonical copy.
      for (const auto& existing : repo_apk_files(repo_dir)) {
        std::error_code sec;
        if (a.size != 0 && fs::file_size(existing, sec) != a.size) continue;
        if (sha256_file(existing) == a.sha256) identical.push_back(existing);
      }
      if (!identical.empty()) {
        // A byte-identical APK is already in repo/ (possibly under an old
        // fdroid long/signer name).  Do not copy a second copy; keep one file
        // (preferring the canonical name) and remove the redundant ones.
        // If the canonical path exists with a different hash, the normal copy
        // below will overwrite it, so every identical side copy is redundant.
        bool canonical_identical = false;
        for (const auto& candidate : identical) {
          if (candidate.filename() == canonical.filename()) canonical_identical = true;
        }
        std::error_code cec;
        const bool canonical_exists = fs::is_regular_file(canonical, cec);
        if (canonical_exists && !canonical_identical) {
          for (const auto& candidate : identical) removal_set.insert(candidate);
        } else {
          fs::path keep = identical.front();
          for (const auto& candidate : identical) {
            if (candidate.filename() == canonical.filename()) {
              keep = candidate;
              break;
            }
          }
          for (const auto& candidate : identical) {
            if (candidate != keep) removal_set.insert(candidate);
          }
          skip_copy = true;
        }
      }
    }
    if (!skip_copy) {
      CopyOp op;
      op.src = a.path;
      op.appid = a.package;
      op.version_code = a.version_code;
      if (needs_sign) {
        if (pol.unsigned_apk != "sign") {
          plan.ok = false;
          plan.error = trf("publish.unsigned_blocked", a.path.filename().string());
          return plan;
        }
        op.dst = repo_unsigned_path(repo) / name;
        plan.signs_unsigned = true;
        ++plan.unsigned_count;
        unsigned_args.push_back(a.package + ":" + std::to_string(a.version_code));
      } else {
        op.dst = repo_dir / name;
      }
      plan.copies.push_back(std::move(op));
    }

    if (in.state != nullptr && in.state->ok && in.state->exists) {
      auto app = in.state->apps.find(a.package);
      if (app != in.state->apps.end()) {
        auto v = app->second.versions.find(a.version_code);
        if (v != app->second.versions.end() && !v->second.sha256.empty() &&
            !a.sha256.empty() && v->second.sha256 != a.sha256) {
          plan.needs_replace = true;
        }
      }
    }
  }

  plan.removals.assign(removal_set.begin(), removal_set.end());
  if (plan.signs_unsigned) {
    Command c;
    c.argv = {"fdroid", "publish", "-e"};
    for (const auto& arg : unsigned_args) c.argv.push_back(arg);
    c.display = display_argv(c.argv);
    plan.commands.push_back(std::move(c));
  }

  const UpdateConfig upd = in.update ? *in.update : UpdateConfig{};
  plan.mutates_repo_apks = upd.rename_apks || upd.delete_unknown;
  if (upd.resize_icons) {
    Command resize;
    resize.argv = {"fdroid", "update", "--icons"};
    resize.display = display_argv(resize.argv);
    resize.destructive = false;
    plan.commands.push_back(std::move(resize));
    plan.resize_icons = true;
  }
  Command update;
  update.argv = {"fdroid", "update"};
  if (upd.rename_apks) update.argv.push_back("--rename-apks");
  if (upd.use_date_from_apk) update.argv.push_back("--use-date-from-apk");
  if (upd.pretty) update.argv.push_back("--pretty");
  if (upd.clean) update.argv.push_back("--clean");
  if (upd.allow_disabled_algorithms) update.argv.push_back("--allow-disabled-algorithms");
  if (upd.delete_unknown) update.argv.push_back("--delete-unknown");
  update.display = display_argv(update.argv);
  update.destructive = upd.delete_unknown;
  plan.commands.push_back(std::move(update));

  if (in.metadata != nullptr && pol.create_metadata) {
    for (const auto& a : *in.apks) {
      auto it = in.metadata->find(a.package);
      if (it == in.metadata->end() || !it->second.exists) {
        plan.create_metadata.push_back(a.package);
      }
    }
    std::sort(plan.create_metadata.begin(), plan.create_metadata.end());
    plan.create_metadata.erase(
        std::unique(plan.create_metadata.begin(), plan.create_metadata.end()),
        plan.create_metadata.end());
  }

  plan.auto_icon = pol.auto_icon;
  if (pol.auto_icon) {
    std::map<std::string, const ApkInfo*> newest;
    for (const auto& a : *in.apks) {
      if (!a.ok()) continue;
      auto& slot = newest[a.package];
      if (slot == nullptr || a.version_code > slot->version_code) slot = &a;
    }
    for (const auto& [id, a] : newest) {
      if (in.metadata != nullptr) {
        auto it = in.metadata->find(id);
        const bool missing = it == in.metadata->end() || !it->second.exists;
        if (missing && !pol.create_metadata) continue;
      }
      const fs::path dir = repo_metadata_dir(repo) / id / "en-US";
      std::error_code ec;
      const bool has_png = fs::exists(dir / "icon.png", ec);
      const bool has_jpg = fs::exists(dir / "icon.jpg", ec);
      const bool has_jpeg = fs::exists(dir / "icon.jpeg", ec);
      // Never replace a localized icon the maintainer already supplied, in
      // any extension F-Droid accepts, unless refresh_icon is explicitly on.
      // Non-PNG icons are still left alone because the extractor writes PNG.
      if (has_jpg || has_jpeg) continue;
      if (has_png && !pol.refresh_icon) continue;
      plan.icons.push_back(IconOp{a->path, dir / "icon.png", id, a->version_code,
                                  has_png && pol.refresh_icon});
    }
  }
  return plan;
}

ExecResult execute_plan(const PublishPlan& plan, const std::vector<ApkInfo>& apks,
                        const Repo& repo, const FdroidConfig& conf,
                        const std::function<void(std::string_view)>& sink,
                        const VerifyCallback& verify) {
  ExecResult out;
  if (!plan.ok) {
    out.all_ok = false;
    out.error = plan.error;
    return out;
  }

  RepoLock lock;
  std::string lock_err;
  if (!lock.acquire(repo.base, &lock_err)) {
    out.all_ok = false;
    out.error = lock_err;
    return out;
  }

  fs::path repo_dir = repo_dir_path(repo);
  std::string err;
  if (!ensure_dir(repo_dir, &err)) {
    out.all_ok = false;
    out.error = err;
    return out;
  }

  Backup backup = make_backup(repo, true, plan.mutates_repo_apks);
  if (!backup.active) {
    out.all_ok = false;
    out.error = trf("publish.backup_failed", backup.dir.string());
    return out;
  }

  auto rollback_now = [&](std::string message) {
    out.all_ok = false;
    out.error = std::move(message);
    std::string rb_err;
    bool ok = rollback(backup, repo, &rb_err);
    out.rolled_back = ok;
    if (!ok) {
      if (!out.error.empty()) out.error += "\n";
      out.error += trf("publish.rollback_failed", rb_err);
    }
    return out;
  };
  auto fail_and_rollback = [&](std::string message) { return rollback_now(std::move(message)); };

  // Remove redundant byte-identical repo APKs before copying/fdroid update;
  // fdroid update rejects duplicate hashes.  They are restored on rollback.
  std::size_t removed_index = 0;
  for (const auto& duplicate : plan.removals) {
    std::error_code rec;
    if (!fs::exists(duplicate, rec)) continue;
    fs::path saved = backup.dir / "removed" / std::to_string(removed_index++) /
                     duplicate.filename();
    fs::create_directories(saved.parent_path(), rec);
    if (!rec) fs::copy_file(duplicate, saved, fs::copy_options::overwrite_existing, rec);
    if (rec) {
      return fail_and_rollback(trf("publish.backup_failed", saved.string()));
    }
    backup.overwritten.emplace_back(saved, duplicate);
    fs::remove(duplicate, rec);
    if (rec) {
      return fail_and_rollback(trf("publish.backup_failed", duplicate.string()));
    }
    if (sink) sink(trf("publish.duplicate_removed", duplicate.filename().string()) + "\n");
  }

  // Create missing metadata skeletons before touching repo/.  Every generated
  // file is recorded so a failed publish removes it again.
  for (const auto& id : plan.create_metadata) {
    const ApkInfo* source = nullptr;
    long long newest = 0;
    std::vector<SkeletonBuild> builds;
    for (const auto& a : apks) {
      if (a.package != id) continue;
      builds.push_back(SkeletonBuild{a.version_code, a.version_name});
      if (source == nullptr || a.version_code > newest) {
        source = &a;
        newest = a.version_code;
      }
    }
    std::string meta_err;
    if (!write_metadata_skeleton(repo, id, source ? source->label : std::string{}, builds,
                                 &meta_err)) {
      return fail_and_rollback(meta_err);
    }
    fs::path meta_file = metadata_path(repo, id);
    backup.created.push_back(meta_file);
    if (sink) sink(trf("publish.meta_created", meta_file.string()) + "\n");
  }

  // fdroid update only extracts launcher icons from resources whose name is
  // <icon_name>.png.  APKs with shrunk or WebP icons end up with no icon in
  // the index, so extract the icon ourselves into the localized metadata
  // directory.  A failure is only a warning: the release still proceeds.
  if (!plan.icons.empty()) {
    std::vector<IconRequest> requests;
    requests.reserve(plan.icons.size());
    std::vector<bool> replaces_existing(plan.icons.size(), false);
    for (std::size_t i = 0; i < plan.icons.size(); ++i) {
      const auto& op = plan.icons[i];
      std::error_code ec;
      const bool exists = fs::exists(op.dst, ec);
      if (exists && op.overwrite) {
        fs::path saved = backup.dir / "icons" / sanitize_name(op.appid) / op.dst.filename();
        fs::create_directories(saved.parent_path(), ec);
        if (!ec) fs::copy_file(op.dst, saved, fs::copy_options::overwrite_existing, ec);
        if (ec) {
          return fail_and_rollback(trf("publish.backup_failed", saved.string()));
        }
        backup.overwritten.emplace_back(saved, op.dst);
        replaces_existing[i] = true;
      }
      requests.push_back(IconRequest{op.src, op.dst, op.overwrite});
    }
    std::vector<IconOutcome> outcomes = extract_apk_icons(requests);
    for (std::size_t i = 0; i < plan.icons.size() && i < outcomes.size(); ++i) {
      const IconOp& op = plan.icons[i];
      const IconOutcome& oc = outcomes[i];
      if (oc.ok) {
        if (!oc.skipped_existing && !replaces_existing[i]) backup.created.push_back(op.dst);
        if (sink) {
          if (oc.skipped_existing) {
            sink(trf("publish.icon_exists", op.appid, op.dst.string()) + "\n");
          } else if (replaces_existing[i]) {
            sink(trf("publish.icon_updated", op.appid, op.dst.string(), oc.source, oc.width,
                     oc.height) +
                 "\n");
          } else {
            sink(trf("publish.icon_extracted", op.appid, op.dst.string(), oc.source,
                     oc.width, oc.height) +
                 "\n");
          }
        }
      } else if (sink) {
        sink("[WARN] " + trf("publish.icon_failed", op.appid, oc.error) + "\n");
      }
    }
  }

  // Copy the APKs, remembering what we created so a failed update can be
  // rolled back.  Existing files are backed up because a replace overwrites
  // them in place.
  for (const auto& op : plan.copies) {
    std::error_code ec;
    fs::path dst = op.dst;
    fs::create_directories(dst.parent_path(), ec);
    if (ec) {
      return rollback_now(trf("err.mkdir", dst.parent_path().string(), ec.message()));
    }
    if (fs::exists(dst, ec)) {
      fs::path saved = backup.dir / "apks" / dst.filename();
      fs::create_directories(saved.parent_path(), ec);
      fs::copy_file(dst, saved, fs::copy_options::overwrite_existing, ec);
      if (ec) {
        return rollback_now(trf("publish.backup_failed", saved.string()));
      }
      backup.overwritten.emplace_back(saved, dst);
    } else {
      backup.created.push_back(dst);
    }
    std::string want = sha256_file(op.src);
    std::string copy_err;
    if (!copy_file_verified(op.src, dst, want, &copy_err)) {
      return rollback_now(std::move(copy_err));
    }
  }

  // fdroid publish moves unsigned/<name> to repo/<name>.  Track that path so
  // a later failure can remove the newly published file too.
  if (plan.signs_unsigned) {
    const fs::path unsigned_dir = repo_unsigned_path(repo);
    for (const auto& op : plan.copies) {
      std::error_code ec;
      if (op.dst.parent_path().lexically_normal() != unsigned_dir.lexically_normal()) continue;
      fs::path published = repo_dir / op.dst.filename();
      if (!fs::exists(published, ec)) backup.created.push_back(published);
    }
  }

  const fs::path base = repo.base;
  for (const auto& cmd : plan.commands) {
    if (sink) sink("$ " + (cmd.display.empty() ? display_argv(cmd.argv) : cmd.display) + "\n");
    CommandResult res;
    res.argv = cmd.argv;
    auto run = run_stream(cmd.argv, base, sink, cmd.env);
    res.exit_code = run.exit_code;
    res.output = run.out;
    if (!run.started) {
      res.skipped = true;
      res.exit_code = 127;
    }
    out.results.push_back(std::move(res));
    if (out.results.back().exit_code != 0) {
      return rollback_now(
          trf("publish.command_failed",
              cmd.display.empty() ? display_argv(cmd.argv) : cmd.display,
              out.results.back().exit_code));
    }
  }

  // Run post-publish verification while the backup is still available.  A
  // verification failure is a publish failure and must not leave a broken
  // index behind.
  if (verify) {
    out.verify = verify();
    if (has_blocking(out.verify)) {
      return rollback_now(tr("ui.verify_failed"));
    }
  }

  prune_backups(backup.dir.parent_path());
  (void)conf;
  return out;
}

std::vector<Issue> verify_publish(const Repo& repo, const std::vector<ApkInfo>& apks,
                                  const FdroidConfig& conf, long long previous_timestamp) {
  std::vector<Issue> r;
  auto block = [&](std::string code, std::string msg, std::string detail = {}, fs::path f = {}) {
    r.push_back(issue(Severity::Block, std::move(code), std::move(msg), std::move(detail), std::move(f)));
  };
  auto warn = [&](std::string code, std::string msg, std::string detail = {}, fs::path f = {}) {
    r.push_back(issue(Severity::Warn, std::move(code), std::move(msg), std::move(detail), std::move(f)));
  };

  RepoState st = load_repo_state(repo);
  if (!st.ok) {
    block("verify.index", trf("verify.index_invalid", st.index_path.string()), st.error, st.index_path);
    return r;
  }
  if (!st.exists) {
    block("verify.index", tr("verify.index_missing"), {}, st.index_path);
    return r;
  }
  if (st.timestamp <= previous_timestamp) {
    warn("verify.timestamp", trf("verify.timestamp", st.timestamp, previous_timestamp));
  } else {
    r.push_back({Severity::Ok, "verify.timestamp.ok", trf("verify.timestamp_ok", st.timestamp), {},
                 st.index_path});
  }

  fs::path repo_dir = repo_dir_path(repo);
  fs::path jar = repo_dir / "index-v1.jar";
  std::error_code ec;
  if (!fs::exists(jar, ec)) {
    warn("verify.jar", tr("verify.jar_missing"), {}, jar);
  }

  // Paths recorded in the index are client-facing URL paths.  Never let a
  // crafted index make verification read outside the repository directory.
  auto resolve_in_repo = [&](const std::string& name) -> fs::path {
    // Index paths are URL paths rooted at the repository directory, so they
    // normally start with "/" (for example "/index-v2.json").
    std::string s = name;
    while (!s.empty() && s.front() == '/') s.erase(0, 1);
    if (s.empty() || s.find('\0') != std::string::npos) return {};
    fs::path rel(s);
    if (rel.is_absolute()) return {};
    for (const auto& part : rel) {
      if (part == "..") return {};
    }
    fs::path norm = (repo_dir / rel).lexically_normal();
    if (norm == repo_dir.lexically_normal()) return {};
    return norm;
  };
  auto json_string = [](const Json* obj, const char* key) -> std::string {
    if (obj == nullptr) return {};
    const Json* v = obj->get(key);
    return v ? v->as_string() : std::string{};
  };

  // index-v2 is authenticated by entry.jar, which signs entry.json.  A stale
  // or truncated entry.json breaks updates for every modern client, so verify
  // the hash chain here instead of trusting fdroid update.
  const fs::path entry_path = repo_dir / "entry.json";
  const std::size_t before_entry = r.size();
  const bool entry_present = fs::exists(entry_path, ec);
  if (!entry_present) {
    block("verify.entry_missing", tr("verify.entry_missing"), {}, entry_path);
  } else {
    Json entry;
    std::string entry_err;
    if (!json_parse_file(entry_path.string(), entry, &entry_err) || !entry.is_object()) {
      block("verify.entry_invalid",
            trf("verify.entry_invalid", entry_err.empty() ? "invalid JSON" : entry_err), {},
            entry_path);
    } else {
      const Json* index_entry = entry.get("index");
      if (index_entry == nullptr || !index_entry->is_object()) {
        block("verify.entry_index_missing", tr("verify.entry_index_missing"), {}, entry_path);
      } else {
        const std::string name = json_string(index_entry, "name");
        const std::string want = json_string(index_entry, "sha256");
        fs::path target = resolve_in_repo(name);
        std::error_code fec;
        if (target.empty() || !fs::exists(target, fec)) {
          block("verify.entry_index_file_missing",
                trf("verify.entry_index_file_missing", name.empty() ? tr("common.none") : name),
                {}, target.empty() ? entry_path : target);
        } else {
          const std::string got = sha256_file(target);
          if (!want.empty() && got != want) {
            block("verify.entry_index_hash", trf("verify.entry_index_hash", want, got), {}, target);
          }
          const Json* sz = index_entry->get("size");
          if (sz != nullptr && sz->is_number()) {
            auto actual = static_cast<long long>(fs::file_size(target, fec));
            if (!fec && sz->as_i64() > 0 && actual != sz->as_i64()) {
              block("verify.entry_index_size", trf("verify.entry_index_size", sz->as_i64(), actual), {},
                    target);
            }
          }
        }
      }
      if (const Json* diffs = entry.get("diffs"); diffs != nullptr && diffs->is_object()) {
        for (const auto& [stamp, de] : diffs->fields()) {
          (void)stamp;
          if (!de.is_object()) continue;
          const std::string name = json_string(&de, "name");
          const std::string want = json_string(&de, "sha256");
          fs::path target = resolve_in_repo(name);
          std::error_code fec;
          if (target.empty() || !fs::exists(target, fec)) {
            block("verify.diff_missing",
                  trf("verify.diff_missing", name.empty() ? stamp : name), {},
                  target);
            continue;
          }
          const std::string got = sha256_file(target);
          if (!want.empty() && got != want) {
            block("verify.diff_hash", trf("verify.diff_hash", name, want, got), {}, target);
          }
        }
      }
    }
  }
  const bool entry_valid = entry_present && r.size() == before_entry;
  const fs::path entry_jar = repo_dir / "entry.jar";
  const bool entry_jar_present = fs::exists(entry_jar, ec);
  bool entry_jar_ok = false;
  if (!entry_jar_present) {
    block("verify.entry_jar_missing", tr("verify.entry_jar_missing"), {}, entry_jar);
  } else {
    static const char* const kJarCheckScript = R"PY(
import sys, zipfile, hashlib, json
try:
    with zipfile.ZipFile(sys.argv[1]) as zf:
        names = zf.namelist()
        if 'entry.json' not in names:
            raise ValueError('entry.json is not present in the jar')
        data = zf.read('entry.json')
        mf = zf.read('META-INF/MANIFEST.MF') if 'META-INF/MANIFEST.MF' in names else b''
        sigs = [n for n in names if n.startswith('META-INF/') and
                n.upper().endswith(('.RSA', '.EC', '.DSA'))]
        sf = [n for n in names if n.startswith('META-INF/') and n.upper().endswith('.SF')]
        print(json.dumps({'ok': True, 'sha256': hashlib.sha256(data).hexdigest(),
                          'signed': bool(sigs and sf and mf)}))
except Exception as e:
    print(json.dumps({'ok': False, 'error': str(e)}, ensure_ascii=False))
)PY";
    RunOutput jr = run_capture({"python3", "-c", kJarCheckScript, entry_jar.string()}, {},
                               {{"PYTHONIOENCODING", "utf-8"}, {"PYTHONUTF8", "1"}});
    Json jj;
    std::string jerr;
    if (jr.exit_code != 0 || !json_parse(jr.out, jj, &jerr) || !jj.is_object()) {
      std::string msg = jr.err.empty() ? jr.out : jr.err;
      if (msg.empty()) msg = jerr.empty() ? "python3 exited " + std::to_string(jr.exit_code) : jerr;
      block("verify.entry_jar_invalid", trf("verify.entry_jar_invalid", msg), {}, entry_jar);
    } else {
      const Json* okv = jj.get("ok");
      if (okv == nullptr || !okv->is_bool() || !okv->as_bool()) {
        const Json* ev = jj.get("error");
        block("verify.entry_jar_invalid",
              trf("verify.entry_jar_invalid",
                  ev ? ev->as_string() : std::string("invalid jar")),
              {}, entry_jar);
      } else {
        const Json* signed_v = jj.get("signed");
        bool signed_ok = signed_v != nullptr && signed_v->is_bool() && signed_v->as_bool();
        if (!signed_ok) {
          block("verify.entry_jar_unsigned", tr("verify.entry_jar_unsigned"), {}, entry_jar);
        } else if (entry_present) {
          const std::string jar_sha = json_string(&jj, "sha256");
          const std::string disk_sha = sha256_file(entry_path);
          if (jar_sha != disk_sha) {
            block("verify.entry_jar_mismatch", tr("verify.entry_jar_mismatch"), {}, entry_jar);
          } else {
            entry_jar_ok = true;
          }
        }
      }
    }
  }
  if (entry_valid && entry_jar_ok) {
    r.push_back({Severity::Ok, "verify.entry_ok", tr("verify.entry_ok"), {}, entry_path});
  }

  // fdroid update rebuilds the whole repository, not just the selected APKs.
  // Verify every version present in the resulting index and additionally
  // check any expected (staged) APKs against the index entry.
  std::map<std::pair<std::string, long long>, const ApkInfo*> todo;
  for (const auto& [id, app] : st.apps) {
    for (const auto& [vc, v] : app.versions) {
      (void)v;
      todo[{id, vc}] = nullptr;
    }
  }
  for (const auto& a : apks) {
    if (!a.package.empty() && a.version_code > 0) todo[{a.package, a.version_code}] = &a;
  }

  int verified = 0;
  for (const auto& [key, expected] : todo) {
    const std::string& package = key.first;
    const long long version_code = key.second;
    auto app = st.apps.find(package);
    if (app == st.apps.end()) {
      block("verify.app", trf("verify.app_missing", package), {},
            expected != nullptr ? expected->path : fs::path{});
      continue;
    }
    auto ver = app->second.versions.find(version_code);
    if (ver == app->second.versions.end()) {
      block("verify.version", trf("verify.version_missing", package, version_code), {},
            expected != nullptr ? expected->path : fs::path{});
      continue;
    }
    const PublishedVersion& v = ver->second;
    fs::path file = resolve_in_repo(v.file_name);
    if (v.file_name.empty() || !fs::exists(file, ec)) {
      block("verify.file", trf("verify.file_missing", package, version_code, v.file_name), {},
            file);
      continue;
    }
    std::string digest = sha256_file(file);
    if (!v.sha256.empty() && digest != v.sha256) {
      block("verify.hash", trf("verify.hash", v.file_name, v.sha256, digest), {}, file);
      continue;
    }
    if (v.size != 0) {
      std::error_code szec;
      auto actual = static_cast<std::uint64_t>(fs::file_size(file, szec));
      if (!szec && actual != v.size) {
        warn("verify.size", trf("verify.size", v.file_name, v.size, actual), {}, file);
      }
    }
    if (v.signer.empty()) {
      block("verify.signer", trf("verify.signer_missing", package, version_code), {}, file);
      continue;
    }
    if (expected != nullptr) {
      if (!expected->sha256.empty() && !v.sha256.empty() &&
          expected->sha256 != v.sha256) {
        block("verify.hash",
              trf("verify.hash", v.file_name, v.sha256, expected->sha256), {}, file);
        continue;
      }
      if (!expected->signer.empty() &&
          canonical_fingerprint(expected->signer) != canonical_fingerprint(v.signer)) {
        block("verify.signer",
              trf("verify.signer_changed", package, short_fingerprint(expected->signer),
                  short_fingerprint(v.signer)),
              {}, file);
        continue;
      }
      if (!expected->version_name.empty() && !v.version_name.empty() &&
          expected->version_name != v.version_name) {
        warn("verify.version_name",
             trf("verify.version_name", package, expected->version_name, v.version_name), {},
             file);
      }
    }
    ++verified;
  }

  if (verified > 0) {
    r.push_back({Severity::Ok, "verify.ok", trf("verify.ok", verified), {}, st.index_path});
  }

  // Icons are generated/copied for the whole repository index.
  for (const auto& [id, app] : st.apps) {
    if (app.icons.empty()) {
      warn("verify.icon_missing", trf("verify.icon_missing", id));
      continue;
    }
    for (const auto& icon : app.icons) {
      fs::path file = resolve_in_repo(icon.file_name);
      std::error_code iec;
      if (!fs::exists(file, iec)) {
        block("verify.icon_file_missing", trf("verify.icon_file_missing", id, icon.file_name), {},
              file);
        continue;
      }
      const std::string got = sha256_file(file);
      if (!icon.sha256.empty() && got != icon.sha256) {
        block("verify.icon_hash", trf("verify.icon_hash", id, icon.file_name, icon.sha256, got),
              {}, file);
      }
    }
  }

  const std::string repo_url = conf.get("repo_url");
  if (!repo_url.empty() && !st.address.empty() && st.address != repo_url) {
    warn("verify.address", trf("verify.address_mismatch", st.address, repo_url));
  }

  if (!fs::exists(repo_dir / "index-v2.json", ec)) {
    block("verify.index", trf("verify.index_missing_path", (repo_dir / "index-v2.json").string()));
  } else if (fs::file_size(repo_dir / "index-v2.json", ec) < 32) {
    block("verify.index", tr("verify.index_empty"));
  }
  return r;
}

}  // namespace frt
