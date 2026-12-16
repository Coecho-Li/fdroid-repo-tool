#include "apk.hpp"

#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>

#include "exec.hpp"
#include "json.hpp"

namespace frt {
namespace {

constexpr const char* kApkScript = R"PY(
import sys, json
try:
    from androguard.core.apk import APK
except Exception:
    try:
        from androguard.core.bytecodes.apk import APK
    except Exception as e:
        print(json.dumps({'__error__': 'androguard not available: ' + str(e)}))
        sys.exit(0)

def as_int(v):
    if v is None:
        return 0
    s = str(v)
    try:
        return int(s, 16) if s.startswith('0x') else int(s)
    except Exception:
        return 0

def resolve(pkg, arsc, value, package):
    if not value:
        return ''
    if not str(value).startswith('@'):
        return str(value)
    try:
        rid = int('0x' + str(value)[1:], 16)
        hit = arsc.get_id(package, rid)
        if hit:
            return str(hit[1])
    except Exception:
        pass
    return str(value)

out = {}
for path in sys.argv[1:]:
    try:
        a = APK(path)
        if not a.is_valid_APK():
            raise ValueError('not a valid APK')
        xml = a.get_android_manifest_xml()
        ns = '{http://schemas.android.com/apk/res/android}'
        pkg = a.get_package()
        vc = None
        vn = None
        try:
            vc = a.get_androidversion_code()
            vn = a.get_androidversion_name()
        except Exception:
            pass
        # Older androguard releases expose only the raw manifest attributes.
        if not vc or not vn:
            try:
                raw = a.xml['AndroidManifest.xml']
            except Exception:
                raw = {}
            if not vc:
                vc = raw.get(ns + 'versionCode')
            if not vn:
                vn = raw.get(ns + 'versionName')
            if not vc:
                vc = xml.get(ns + 'versionCode')
            if not vn:
                vn = xml.get(ns + 'versionName')
        arsc = None
        try:
            arsc = a.get_android_resources()
        except Exception:
            pass
        if arsc is not None and vn:
            vn = resolve(pkg, arsc, vn, pkg)
        app = xml.find('application')
        debuggable = False
        test_only = False
        if app is not None:
            debuggable = str(app.get(ns + 'debuggable', '')).lower() == 'true'
            test_only = str(app.get(ns + 'testOnly', '')).lower() == 'true'
        abis = set()
        for f in a.get_files():
            parts = f.split('/')
            if len(parts) > 2 and parts[0] == 'lib':
                abis.add(parts[1])
        label = ''
        try:
            label = a.get_app_name() or ''
        except Exception:
            label = ''
        out[path] = {
            'ok': True,
            'package': pkg or '',
            'versionCode': as_int(vc),
            'versionName': str(vn or ''),
            'label': str(label),
            'minSdk': as_int(a.get_min_sdk_version()),
            'targetSdk': as_int(a.get_target_sdk_version()),
            'debuggable': debuggable,
            'testOnly': test_only,
            'abis': sorted(abis),
        }
    except Exception as e:
        out[path] = {'ok': False, 'error': str(e)}
print(json.dumps(out, ensure_ascii=False))
)PY";

std::string escape_field(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (char c : s) {
    switch (c) {
      case '%': out += "%25"; break;
      case '\t': out += "%09"; break;
      case '\n': out += "%0A"; break;
      case '\r': out += "%0D"; break;
      default: out.push_back(c);
    }
  }
  return out;
}

std::string unescape_field(const std::string& s) {
  auto hex = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
  };
  std::string out;
  out.reserve(s.size());
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '%' && i + 2 < s.size()) {
      int h = hex(s[i + 1]);
      int l = hex(s[i + 2]);
      if (h >= 0 && l >= 0) {
        out.push_back(static_cast<char>(h * 16 + l));
        i += 2;
        continue;
      }
    }
    out.push_back(s[i]);
  }
  return out;
}

std::vector<std::string> split(const std::string& s, char sep) {
  std::vector<std::string> out;
  std::size_t start = 0;
  while (true) {
    auto p = s.find(sep, start);
    out.push_back(s.substr(start, p == std::string::npos ? std::string::npos : p - start));
    if (p == std::string::npos) break;
    start = p + 1;
  }
  return out;
}

std::string join(const std::vector<std::string>& v, char sep) {
  std::string out;
  for (const auto& x : v) {
    if (!out.empty()) out.push_back(sep);
    out += x;
  }
  return out;
}

std::uint64_t to_u64(const std::string& s) {
  std::uint64_t v = 0;
  for (char c : s) {
    if (c < '0' || c > '9') return 0;
    v = v * 10 + static_cast<std::uint64_t>(c - '0');
  }
  return v;
}

long long to_ll(const std::string& s) {
  char* end = nullptr;
  long long v = std::strtoll(s.c_str(), &end, 10);
  return (end && *end == '\0') ? v : 0;
}

fs::path default_cache_root() {
  if (auto e = std::getenv("FRT_CACHE"); e && *e) return fs::path(e);
  if (auto e = std::getenv("XDG_CACHE_HOME"); e && *e) return fs::path(e) / "fdroid-repo-tool";
  if (auto e = std::getenv("HOME"); e && *e) return fs::path(e) / ".cache" / "fdroid-repo-tool";
  return fs::path("/tmp/fdroid-repo-tool-cache");
}

struct CachedApk {
  std::uint64_t size = 0;
  std::int64_t mtime = 0;
  ApkInfo info;
};

using ApkCache = std::map<std::string, CachedApk>;

std::int64_t file_mtime_count(const fs::path& p) {
  std::error_code ec;
  auto t = fs::last_write_time(p, ec);
  if (ec) return 0;
  return static_cast<std::int64_t>(t.time_since_epoch().count());
}

ApkCache load_cache(const fs::path& file) {
  ApkCache c;
  std::ifstream in(file);
  if (!in) return c;
  std::string line;
  bool header = false;
  while (std::getline(in, line)) {
    if (line.empty()) continue;
    if (line[0] == '#') {
      header = line.find("v1") != std::string::npos;
      continue;
    }
    if (!header) continue;
    auto f = split(line, '\t');
    if (f.size() != 20) continue;
    CachedApk e;
    e.size = to_u64(f[1]);
    e.mtime = to_ll(f[2]);
    e.info.path = unescape_field(f[0]);
    e.info.size = e.size;
    e.info.sha256 = unescape_field(f[3]);
    e.info.package = unescape_field(f[4]);
    e.info.version_code = to_ll(f[5]);
    e.info.version_name = unescape_field(f[6]);
    e.info.label = unescape_field(f[7]);
    e.info.min_sdk = static_cast<int>(to_ll(f[8]));
    e.info.target_sdk = static_cast<int>(to_ll(f[9]));
    e.info.debuggable = f[10] == "1";
    e.info.test_only = f[11] == "1";
    if (!f[12].empty()) e.info.abis = split(unescape_field(f[12]), ',');
    e.info.signer = unescape_field(f[13]);
    if (!f[14].empty()) e.info.signers = split(unescape_field(f[14]), ',');
    e.info.signature_ok = f[15] == "1";
    e.info.v1_signed = f[16] == "1";
    e.info.v2_signed = f[17] == "1";
    e.info.v3_signed = f[18] == "1";
    e.info.error = unescape_field(f[19]);
    c.emplace(e.info.path.lexically_normal().string(), std::move(e));
  }
  return c;
}

void save_cache(const fs::path& file, const ApkCache& cache) {
  std::error_code ec;
  fs::create_directories(file.parent_path(), ec);
  ApkCache keep;
  for (const auto& [k, v] : cache) {
    if (fs::exists(k, ec)) keep.emplace(k, v);
  }
  auto tmp = fs::path(file.string() + ".tmp." + std::to_string(::getpid()));
  {
    std::ofstream out(tmp, std::ios::trunc);
    if (!out) return;
    out << "# fdroid-repo-tool apk cache v1\n";
    for (const auto& [k, e] : keep) {
      const ApkInfo& a = e.info;
      out << escape_field(k) << '\t' << e.size << '\t' << e.mtime << '\t'
          << escape_field(a.sha256) << '\t' << escape_field(a.package) << '\t'
          << a.version_code << '\t' << escape_field(a.version_name) << '\t'
          << escape_field(a.label) << '\t' << a.min_sdk << '\t' << a.target_sdk << '\t'
          << (a.debuggable ? 1 : 0) << '\t' << (a.test_only ? 1 : 0) << '\t'
          << escape_field(join(a.abis, ',')) << '\t' << escape_field(a.signer) << '\t'
          << escape_field(join(a.signers, ',')) << '\t' << (a.signature_ok ? 1 : 0) << '\t'
          << (a.v1_signed ? 1 : 0) << '\t' << (a.v2_signed ? 1 : 0) << '\t'
          << (a.v3_signed ? 1 : 0) << '\t' << escape_field(a.error) << '\n';
    }
  }
  fs::rename(tmp, file, ec);
  if (ec) fs::remove(tmp, ec);
}

std::string python_json(const std::vector<std::string>& paths, std::string* error) {
  std::vector<std::string> argv = {"python3", "-c", kApkScript};
  for (const auto& p : paths) argv.push_back(p);
  auto r = run_capture(argv, {}, {{"PYTHONIOENCODING", "utf-8"}, {"PYTHONUTF8", "1"}});
  if (r.exit_code != 0 || r.out.empty()) {
    if (error) {
      std::string msg = r.err;
      if (msg.empty()) msg = r.out;
      if (msg.empty()) msg = "python3 exited " + std::to_string(r.exit_code);
      *error = msg;
    }
    return {};
  }
  return r.out;
}

struct SigResult {
  bool ok = false;
  bool v1 = false;
  bool v2 = false;
  bool v3 = false;
  std::vector<std::string> signers;
  std::string detail;
};

SigResult apksigner_verify(const fs::path& path) {
  SigResult s;
  auto r = run_capture({"apksigner", "verify", "--verbose", "--print-certs", path.string()});
  s.detail = r.out;
  if (!r.err.empty()) {
    if (!s.detail.empty() && s.detail.back() != '\n') s.detail.push_back('\n');
    s.detail += r.err;
  }
  s.ok = (r.exit_code == 0);
  std::istringstream is(r.out);
  std::string line;
  while (std::getline(is, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    auto digest = line.find("certificate SHA-256 digest:");
    if (digest != std::string::npos) {
      std::string v = line.substr(digest + std::string("certificate SHA-256 digest:").size());
      std::string clean;
      for (char c : v) {
        if (std::isxdigit(static_cast<unsigned char>(c))) clean.push_back(static_cast<char>(std::tolower(c)));
      }
      if (clean.size() == 64) s.signers.push_back(clean);
    }
    auto scheme = [&](const char* label) {
      return line.find(label) != std::string::npos &&
             line.find("true") != std::string::npos;
    };
    if (scheme("Verified using v1 scheme")) s.v1 = true;
    if (scheme("Verified using v2 scheme")) s.v2 = true;
    if (scheme("Verified using v3 scheme")) s.v3 = true;
  }
  std::sort(s.signers.begin(), s.signers.end());
  s.signers.erase(std::unique(s.signers.begin(), s.signers.end()), s.signers.end());
  if (s.ok && s.signers.empty()) s.ok = false;
  return s;
}

void fill_one(ApkInfo& a, const fs::path& file, const Json* j, bool with_signature) {
  a.path = file;
  a.size = file_size_of(file);
  a.sha256 = sha256_file(file);
  if (j != nullptr && j->is_object()) {
    const Json* ok = j->get("ok");
    if (ok == nullptr || !ok->as_bool()) {
      const Json* e = j->get("error");
      a.error = e ? e->as_string() : "cannot read APK";
      return;
    }
    if (const Json* v = j->get("package")) a.package = v->as_string();
    if (const Json* v = j->get("versionCode")) a.version_code = v->as_i64();
    if (const Json* v = j->get("versionName")) a.version_name = v->as_string();
    if (const Json* v = j->get("label")) a.label = v->as_string();
    if (const Json* v = j->get("minSdk")) a.min_sdk = static_cast<int>(v->as_i64());
    if (const Json* v = j->get("targetSdk")) a.target_sdk = static_cast<int>(v->as_i64());
    if (const Json* v = j->get("debuggable")) a.debuggable = v->as_bool();
    if (const Json* v = j->get("testOnly")) a.test_only = v->as_bool();
    if (const Json* v = j->get("abis"); v && v->is_array()) {
      for (const auto& x : v->items()) a.abis.push_back(x.as_string());
    }
  }
  if (with_signature) {
    SigResult s = apksigner_verify(file);
    a.signature_ok = s.ok;
    a.v1_signed = s.v1;
    a.v2_signed = s.v2;
    a.v3_signed = s.v3;
    a.signers = s.signers;
    if (!s.signers.empty()) a.signer = s.signers.front();
  }
}

std::vector<fs::path> collect_apks(const fs::path& dir, int max_depth) {
  std::vector<fs::path> out;
  std::error_code ec;
  if (max_depth == 1) {
    for (auto& e : fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, ec)) {
      if (e.is_regular_file(ec) && e.path().extension() == ".apk") out.push_back(e.path());
    }
  } else {
    fs::recursive_directory_iterator it(
        dir, fs::directory_options::skip_permission_denied, ec);
    const fs::recursive_directory_iterator end;
    for (; it != end; it.increment(ec)) {
      if (ec) {
        ec.clear();
        continue;
      }
      std::error_code de;
      if (it->is_directory(de)) {
        if (it.depth() == 0 && it->path().filename() == "rejected") {
          it.disable_recursion_pending();
          continue;
        }
        if (max_depth > 0 && it.depth() + 1 >= max_depth) it.disable_recursion_pending();
        continue;
      }
      if (!it->is_regular_file(de)) continue;
      if (max_depth > 0 && it.depth() >= max_depth) continue;
      if (it->path().extension() == ".apk") out.push_back(it->path());
    }
  }
  std::sort(out.begin(), out.end());
  return out;
}

}  // namespace

std::string apk_canonical_name(const std::string& appid, long long version_code) {
  return appid + "_" + std::to_string(version_code) + ".apk";
}

std::string short_fingerprint(const std::string& sha256) {
  if (sha256.size() >= 8) return sha256.substr(0, 8);
  return sha256;
}

ApkInfo read_apk(const fs::path& path, bool use_cache) {
  (void)use_cache;
  ApkInfo a;
  fill_one(a, path, nullptr, true);
  // Metadata is re-read through the batch path in scan_apks; a single file
  // read is mainly useful for tests, so ask Python for it directly.
  std::string err;
  auto text = python_json({path.lexically_normal().string()}, &err);
  if (text.empty()) {
    a.error = err;
    return a;
  }
  Json j;
  if (!json_parse(text, j, &err) || !j.is_object()) {
    a.error = err.empty() ? "bad helper output" : err;
    return a;
  }
  const Json* rec = j.get(path.lexically_normal().string());
  if (rec == nullptr && !j.fields().empty()) rec = &j.fields().begin()->second;
  if (rec != nullptr) {
    fill_one(a, path, rec, true);
  } else {
    a.error = "helper returned no result";
  }
  return a;
}

std::vector<ApkInfo> scan_apks(const fs::path& dir, int max_depth, bool use_cache) {
  std::vector<ApkInfo> out;
  auto files = collect_apks(dir, max_depth);
  if (files.empty()) return out;

  fs::path cache_file = default_cache_root() / "apk-index.tsv";
  ApkCache cache;
  if (use_cache) cache = load_cache(cache_file);

  std::vector<fs::path> miss;
  for (const auto& p : files) {
    std::error_code ec;
    auto size = static_cast<std::uint64_t>(fs::file_size(p, ec));
    if (ec) size = 0;
    auto mtime = file_mtime_count(p);
    auto key = p.lexically_normal().string();
    auto it = cache.find(key);
    if (it != cache.end() && it->second.size == size && it->second.mtime == mtime &&
        it->second.info.error.empty()) {
      ApkInfo a = it->second.info;
      a.path = p;
      a.size = it->second.size;
      out.push_back(std::move(a));
    } else {
      miss.push_back(p);
    }
  }

  if (!miss.empty()) {
    std::vector<std::string> paths;
    for (const auto& p : miss) paths.push_back(p.lexically_normal().string());
    std::string err;
    auto text = python_json(paths, &err);
    Json j;
    bool have_json = !text.empty() && json_parse(text, j, &err) && j.is_object();
    if (!have_json) {
      // Without androguard we cannot read the package name; report one issue
      // per file instead of silently dropping the APKs.
      for (const auto& p : miss) {
        ApkInfo a;
        a.path = p;
        a.size = file_size_of(p);
        a.sha256 = sha256_file(p);
        a.error = err.empty() ? "APK helper failed" : err;
        out.push_back(std::move(a));
      }
    } else {
      if (const Json* top = j.get("__error__")) {
        for (const auto& p : miss) {
          ApkInfo a;
          a.path = p;
          a.size = file_size_of(p);
          a.sha256 = sha256_file(p);
          a.error = top->as_string();
          out.push_back(std::move(a));
        }
      } else {
        for (const auto& p : miss) {
          auto key = p.lexically_normal().string();
          const Json* rec = j.get(key);
          ApkInfo a;
          fill_one(a, p, rec, true);
          out.push_back(a);
          if (a.error.empty()) {
            auto size = file_size_of(p);
            cache[key] = CachedApk{size, file_mtime_count(p), a};
          }
        }
      }
    }
  }

  std::sort(out.begin(), out.end(), [](const ApkInfo& x, const ApkInfo& y) {
    if (x.package != y.package) return x.package < y.package;
    if (x.version_code != y.version_code) return x.version_code < y.version_code;
    return x.path < y.path;
  });
  if (use_cache) save_cache(cache_file, cache);
  return out;
}

}  // namespace frt
