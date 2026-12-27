#include "stage.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <chrono>
#include <cstdlib>
#include <map>
#include <set>
#include <vector>

#if defined(__linux__)
#include <linux/fs.h>
#include <sys/ioctl.h>
#endif

#include "apk.hpp"
#include "config.hpp"
#include "exec.hpp"
#include "i18n.hpp"

namespace frt {
namespace {

std::string env(const char* name) {
  const char* v = std::getenv(name);
  return v ? std::string(v) : std::string{};
}

bool clone_file(const fs::path& src, const fs::path& dst, std::string* err) {
#if defined(__linux__) && defined(FICLONE)
  int in = ::open(src.c_str(), O_RDONLY | O_CLOEXEC);
  if (in >= 0) {
    int out = ::open(dst.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    if (out >= 0) {
      int rc = ::ioctl(out, FICLONE, in);
      ::close(out);
      ::close(in);
      if (rc == 0) return true;
      std::error_code ec;
      fs::remove(dst, ec);
    } else {
      ::close(in);
    }
  }
#endif
  std::error_code ec;
  fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
  if (ec) {
    if (err) *err = trf("stage.copy_failed", src.string(), dst.string(), ec.message());
    return false;
  }
  return true;
}

void prune_stage_root(const fs::path& base) {
  std::error_code ec;
  auto now = fs::file_time_type::clock::now();
  for (auto& e : fs::directory_iterator(base, fs::directory_options::skip_permission_denied, ec)) {
    if (!e.is_directory(ec)) continue;
    if (e.path().filename().string().rfind("run-", 0) != 0) continue;
    std::error_code te;
    auto ts = fs::last_write_time(e.path(), te);
    if (te) continue;
    if (now - ts > std::chrono::hours(24 * 7)) fs::remove_all(e.path(), ec);
  }
}

}  // namespace

fs::path default_cache_root() {
  if (auto e = env("FRT_CACHE"); !e.empty()) return expand_user(e);
  std::string xdg = env("XDG_CACHE_HOME");
  fs::path base = xdg.empty() ? expand_user("~/.cache") : fs::path(xdg);
  return base / "fdroid-repo-tool";
}

fs::path default_stage_root() {
  if (auto e = env("FRT_STAGE"); !e.empty()) return expand_user(e);
  return default_cache_root() / "stage";
}

StageResult stage_apks(const std::vector<ApkInfo>& apks, const fs::path& root) {
  StageResult r;
  if (apks.empty()) {
    r.error = tr("stage.nothing");
    return r;
  }

  std::map<std::string, std::pair<fs::path, std::string>> by_name;
  std::vector<ApkInfo> unique;
  for (const auto& a : apks) {
    std::string name = apk_canonical_name(a.package, a.version_code);
    std::error_code ec;
    if (!fs::is_regular_file(a.path, ec)) {
      r.error = trf("stage.missing", a.path.string());
      return r;
    }
    std::string digest = a.sha256.empty() ? sha256_file(a.path) : a.sha256;
    auto it = by_name.find(name);
    if (it != by_name.end()) {
      if (it->second.second == digest) continue;  // byte-identical copy
      r.error = trf("stage.duplicate", name, it->second.first.string(), a.path.string());
      return r;
    }
    by_name.emplace(name, std::make_pair(a.path, digest));
    unique.push_back(a);
  }

  fs::path base = root.empty() ? default_stage_root() : root;
  std::error_code ec;
  fs::create_directories(base, ec);
  if (ec) {
    r.error = trf("stage.mkdir_failed", base.string(), ec.message());
    return r;
  }
  prune_stage_root(base);
  auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  fs::path dir = base / ("run-" + std::to_string(::getpid()) + "-" + std::to_string(stamp));
  fs::create_directories(dir, ec);
  if (ec) {
    r.error = trf("stage.mkdir_failed", dir.string(), ec.message());
    return r;
  }

  std::vector<ApkInfo> staged;
  for (const auto& a : unique) {
    std::string name = apk_canonical_name(a.package, a.version_code);
    fs::path dst = dir / name;
    std::string err;
    auto before = file_size_of(a.path);
    if (!clone_file(a.path, dst, &err)) {
      fs::remove_all(dir);
      r.error = err.empty() ? trf("stage.copy_failed", a.path.string(), dst.string(), "?") : err;
      return r;
    }
    if (file_size_of(dst) != before) {
      fs::remove_all(dir);
      r.error = trf("stage.size_mismatch", a.path.string());
      return r;
    }
    if (!a.sha256.empty()) {
      std::string got = sha256_file(dst);
      if (got != a.sha256) {
        fs::remove_all(dir);
        r.error = trf("publish.copy_mismatch", name, a.sha256, got);
        return r;
      }
    }
    ApkInfo copy = a;
    copy.path = dst;
    staged.push_back(std::move(copy));
    ++r.copied;
  }

  r.ok = true;
  r.dir = dir;
  r.apks = std::move(staged);
  return r;
}

void cleanup_stage(const fs::path& dir) {
  if (dir.empty()) return;
  std::error_code ec;
  fs::remove_all(dir, ec);
}

}  // namespace frt
