#include "yaml.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

#include "config.hpp"
#include "exec.hpp"
#include "json.hpp"

namespace frt {
namespace {

constexpr const char* kConfigScript = R"PY(
import os, sys, json
try:
    import yaml
except Exception as e:
    print(json.dumps({'ok': False, 'error': 'PyYAML not available: ' + str(e)}))
    sys.exit(0)
try:
    with open(sys.argv[1], 'r', encoding='utf-8') as f:
        d = yaml.safe_load(f) or {}
    if not isinstance(d, dict):
        raise ValueError('top level is not a mapping')
    def flat(v):
        if v is None:
            return ''
        if isinstance(v, dict) and set(v.keys()) == {'env'}:
            return os.environ.get(str(v['env']), '')
        if isinstance(v, bool):
            return 'true' if v else 'false'
        if isinstance(v, (int, float, str)):
            return str(v)
        return ''
    print(json.dumps({'ok': True, 'values': {str(k): flat(v) for k, v in d.items()}}, ensure_ascii=False))
except Exception as e:
    print(json.dumps({'ok': False, 'error': str(e)}, ensure_ascii=False))
)PY";

constexpr const char* kMetadataScript = R"PY(
import sys, json
try:
    import yaml
except Exception as e:
    print(json.dumps({'ok': False, 'error': 'PyYAML not available: ' + str(e)}))
    sys.exit(0)

def as_str(v):
    if v is None:
        return ''
    if isinstance(v, bool):
        return 'true' if v else 'false'
    if isinstance(v, (int, float, str)):
        return str(v)
    return ''

def as_int(v):
    try:
        return int(v)
    except Exception:
        return 0

def as_bool(v):
    if isinstance(v, bool):
        return v
    return str(v).strip().lower() in ('1', 'true', 'yes')

try:
    with open(sys.argv[1], 'r', encoding='utf-8') as f:
        d = yaml.safe_load(f) or {}
    if not isinstance(d, dict):
        raise ValueError('top level is not a mapping')
    scalars = {}
    lists = {}
    for k, v in d.items():
        if isinstance(v, list):
            lists[str(k)] = [as_str(x) for x in v]
        elif isinstance(v, dict):
            continue
        else:
            scalars[str(k)] = as_str(v)
    builds = []
    for b in (d.get('Builds') or []):
        if not isinstance(b, dict):
            continue
        builds.append({
            'versionCode': as_int(b.get('versionCode')),
            'versionName': as_str(b.get('versionName')),
            'disable': as_bool(b.get('disable')),
            'binary': as_bool(b.get('binary')),
            'commit': as_str(b.get('commit')),
        })
    allowed = []
    for k in ('AllowedAPKSigningKeys', 'allowedAPKSigningKeys'):
        v = d.get(k)
        if isinstance(v, list):
            allowed.extend(as_str(x) for x in v)
    print(json.dumps({'ok': True, 'scalars': scalars, 'lists': lists,
                      'builds': builds, 'allowed_keys': allowed}, ensure_ascii=False))
except Exception as e:
    print(json.dumps({'ok': False, 'error': str(e)}, ensure_ascii=False))
)PY";

constexpr const char* kSaveMetadataScript = R"PY(
import sys, json, os, tempfile
try:
    import yaml
except Exception as e:
    print(json.dumps({'ok': False, 'error': 'PyYAML not available: ' + str(e)}))
    sys.exit(0)
try:
    path = sys.argv[1]
    payload = json.loads(sys.argv[2])
    class BlockStr(str):
        pass
    def represent_block(dumper, value):
        return dumper.represent_scalar('tag:yaml.org,2002:str', value, style='|')
    yaml.add_representer(BlockStr, represent_block, Dumper=yaml.SafeDumper)
    data = {}
    if os.path.exists(path):
        with open(path, 'r', encoding='utf-8') as f:
            data = yaml.safe_load(f) or {}
    if not isinstance(data, dict):
        raise ValueError('top level is not a mapping')
    for key in ('Name', 'Summary', 'Description', 'License', 'SourceCode',
                'IssueTracker', 'WebSite', 'AuthorName'):
        value = payload.get(key) or ''
        if '\n' in value:
            value = BlockStr(value)
        if value:
            data[key] = value
        else:
            data.pop(key, None)
    cats = [c for c in payload.get('Categories') or [] if c]
    if cats:
        data['Categories'] = cats
    else:
        data.pop('Categories', None)
    vc = int(payload.get('versionCode') or 0)
    vn = payload.get('versionName') or ''
    if vc:
        builds = data.get('Builds')
        if not isinstance(builds, list):
            builds = []
        found = None
        for build in builds:
            if not isinstance(build, dict):
                continue
            try:
                code = int(build.get('versionCode') or 0)
            except Exception:
                code = 0
            if code == vc:
                found = build
                break
        if found is None:
            found = {'versionCode': vc}
            if vn:
                found['versionName'] = vn
            builds.insert(0, found)
        elif vn:
            found['versionName'] = vn
        data['Builds'] = builds
    directory = os.path.dirname(path) or '.'
    fd, tmp = tempfile.mkstemp(prefix='.metadata-', dir=directory)
    try:
        with os.fdopen(fd, 'w', encoding='utf-8') as f:
            yaml.safe_dump(data, f, allow_unicode=True, sort_keys=False,
                           default_flow_style=False, width=120)
            f.flush()
            os.fsync(f.fileno())
        os.chmod(tmp, 0o644)
        os.replace(tmp, path)
    except Exception:
        try:
            os.unlink(tmp)
        except Exception:
            pass
        raise
    print(json.dumps({'ok': True}, ensure_ascii=False))
except Exception as e:
    print(json.dumps({'ok': False, 'error': str(e)}, ensure_ascii=False))
)PY";

RunOutput run_python(const std::string& script, const std::vector<std::string>& args) {
  std::vector<std::string> argv = {"python3", "-c", script};
  for (const auto& a : args) argv.push_back(a);
  return run_capture(argv, {}, {{"PYTHONIOENCODING", "utf-8"}, {"PYTHONUTF8", "1"}});
}

Json parse_helper(const RunOutput& r, std::string* error) {
  Json j;
  std::string err;
  if (!json_parse(r.out, j, &err)) {
    if (error) {
      std::string msg = r.err;
      if (msg.empty()) msg = r.out;
      if (msg.empty()) {
        msg = r.exit_code != 0 ? ("python3 exited " + std::to_string(r.exit_code))
                               : ("helper returned invalid JSON: " + err);
      }
      *error = msg;
    }
    return j;
  }
  return j;
}

std::string yaml_scalar(const std::string& s) {
  // Always emit a double-quoted YAML scalar so newlines, quotes and control
  // characters from APK-derived strings cannot break the generated document.
  std::string out = "\"";
  for (unsigned char c : s) {
    switch (c) {
      case '\\': out += "\\\\"; break;
      case '"': out += "\\\""; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20 || c == 0x7f) {
          char buf[8];
          std::snprintf(buf, sizeof buf, "\\x%02x", c);
          out += buf;
        } else {
          out.push_back(static_cast<char>(c));
        }
    }
  }
  out += '"';
  return out;
}

bool directory_writable(const fs::path& p) {
  std::error_code ec;
  if (!fs::exists(p, ec)) {
    fs::create_directories(p, ec);
    if (ec) return false;
  }
  return access(p.c_str(), W_OK) == 0;
}

}  // namespace

bool python_ready(std::string* detail) {
  auto r = run_capture({"python3", "--version"});
  if (r.exit_code != 0) {
    if (detail) *detail = r.err.empty() ? (r.out.empty() ? "python3 not found" : r.out) : r.err;
    return false;
  }
  return true;
}

bool python_yaml_ready(std::string* detail) {
  auto r = run_capture({"python3", "-c", "import yaml; print(yaml.__version__)"});
  if (r.exit_code != 0) {
    if (detail) {
      *detail = r.err.empty() ? (r.out.empty() ? "PyYAML not installed" : r.out) : r.err;
    }
    return false;
  }
  if (detail) *detail = r.out;
  return true;
}

FdroidConfig load_fdroid_config(const Repo& repo) {
  FdroidConfig c;
  c.path = repo.config.is_absolute() ? repo.config : repo.base / repo.config;
  std::error_code ec;
  if (!fs::exists(c.path, ec)) {
    c.error = "config not found: " + c.path.string();
    return c;
  }
  if (!python_ready(&c.error)) return c;
  auto r = run_python(kConfigScript, {c.path.string()});
  auto j = parse_helper(r, &c.error);
  if (!c.error.empty()) return c;
  const Json* ok = j.get("ok");
  if (ok != nullptr && ok->is_bool() && !ok->boolean) {
    const Json* e = j.get("error");
    c.error = e ? e->as_string() : "cannot parse config";
    return c;
  }
  if (const Json* values = j.get("values"); values && values->is_object()) {
    for (const auto& [k, v] : values->fields()) c.values[k] = v.as_string();
  }
  c.ok = true;
  return c;
}

long long FdroidConfig::number(const std::string& key, long long def) const {
  auto it = values.find(key);
  if (it == values.end() || it->second.empty()) return def;
  char* end = nullptr;
  long long v = std::strtoll(it->second.c_str(), &end, 10);
  return (end && *end == '\0') ? v : def;
}

std::string FdroidConfig::keystore_path(const Repo& repo) const {
  auto it = values.find("keystore");
  if (it == values.end() || it->second.empty() || it->second == "NONE") return {};
  fs::path p = expand_user(it->second);
  if (!p.is_absolute()) p = repo.base / p;
  return p.string();
}

fs::path metadata_path(const Repo& repo, const std::string& appid) {
  fs::path dir = repo.metadata.is_absolute() ? repo.metadata : repo.base / repo.metadata;
  return dir / (appid + ".yml");
}

MetadataInfo load_metadata(const Repo& repo, const std::string& appid) {
  MetadataInfo m;
  m.appid = appid;
  m.path = metadata_path(repo, appid);
  std::error_code ec;
  if (!fs::exists(m.path, ec)) {
    m.ok = true;  // absence is reported by checks, not a parse failure
    return m;
  }
  m.exists = true;
  auto r = run_python(kMetadataScript, {m.path.string()});
  auto j = parse_helper(r, &m.error);
  if (!m.error.empty()) return m;
  const Json* ok = j.get("ok");
  if (ok != nullptr && ok->is_bool() && !ok->boolean) {
    const Json* e = j.get("error");
    m.error = e ? e->as_string() : "cannot parse metadata";
    return m;
  }
  if (const Json* scalars = j.get("scalars"); scalars && scalars->is_object()) {
    for (const auto& [k, v] : scalars->fields()) m.scalars[k] = v.as_string();
  }
  if (const Json* lists = j.get("lists"); lists && lists->is_object()) {
    for (const auto& [k, v] : lists->fields()) {
      if (!v.is_array()) continue;
      auto& out = m.lists[k];
      for (const auto& item : v.items()) out.push_back(item.as_string());
    }
  }
  if (const Json* builds = j.get("builds"); builds && builds->is_array()) {
    for (const auto& b : builds->items()) {
      if (!b.is_object()) continue;
      BuildInfo bi;
      if (const Json* vc = b.get("versionCode")) bi.version_code = vc->as_i64();
      if (const Json* vn = b.get("versionName")) bi.version_name = vn->as_string();
      if (const Json* d = b.get("disable")) bi.disable = d->as_bool();
      if (const Json* b2 = b.get("binary")) bi.binary = b2->as_bool();
      if (const Json* cm = b.get("commit")) bi.commit = cm->as_string();
      m.builds.push_back(std::move(bi));
    }
  }
  if (const Json* keys = j.get("allowed_keys"); keys && keys->is_array()) {
    for (const auto& k : keys->items()) m.allowed_keys.push_back(k.as_string());
  }
  m.ok = true;
  return m;
}

std::map<std::string, MetadataInfo> load_metadata_for(const Repo& repo,
                                                       const std::vector<std::string>& appids) {
  std::map<std::string, MetadataInfo> out;
  for (const auto& id : appids) out[id] = load_metadata(repo, id);
  return out;
}

bool write_metadata_skeleton(const Repo& repo, const std::string& appid,
                             const std::string& display_name,
                             const std::vector<SkeletonBuild>& builds,
                             std::string* error) {
  fs::path p = metadata_path(repo, appid);
  std::error_code ec;
  if (fs::exists(p, ec)) {
    if (error) *error = "metadata already exists: " + p.string();
    return false;
  }
  if (!p.parent_path().empty()) {
    fs::create_directories(p.parent_path(), ec);
    if (ec) {
      if (error) *error = "cannot create " + p.parent_path().string() + ": " + ec.message();
      return false;
    }
  }
  if (!directory_writable(p.parent_path())) {
    if (error) *error = "metadata directory is not writable: " + p.parent_path().string();
    return false;
  }
  std::string name = display_name.empty() ? appid : display_name;
  std::vector<SkeletonBuild> versions = builds;
  std::sort(versions.begin(), versions.end(),
            [](const SkeletonBuild& a, const SkeletonBuild& b) {
              return a.version_code > b.version_code;
            });
  versions.erase(std::unique(versions.begin(), versions.end(),
                             [](const SkeletonBuild& a, const SkeletonBuild& b) {
                               return a.version_code == b.version_code;
                             }),
                 versions.end());
  long long newest = versions.empty() ? 0 : versions.front().version_code;
  std::ostringstream os;
  os << "# created by fdroid-repo-tool; review the fields before publishing\n";
  os << "# TODO: fill in Summary, Description, License, SourceCode, etc.\n";
  (void)repo;
  // Only write fields that were actually derived from the APK.  Empty scalar
  // fields are omitted on purpose: fdroidserver applies its own defaults and
  // some code paths expect a non-empty License.
  os << "Categories:\n  - 'Uncategorized'\n";
  os << "Name: " << yaml_scalar(name) << "\n";
  if (!versions.empty()) {
    os << "Builds:\n";
    for (const auto& b : versions) {
      os << "  - versionCode: " << b.version_code << "\n";
      if (!b.version_name.empty()) {
        os << "    versionName: " << yaml_scalar(b.version_name) << "\n";
      }
    }
  }
  if (newest > 0) os << "CurrentVersionCode: " << newest << "\n";

  fs::path tmp = p;
  tmp += ".tmp";
  {
    std::ofstream out(tmp, std::ios::trunc);
    if (!out) {
      if (error) *error = "cannot write " + tmp.string();
      return false;
    }
    out << os.str();
    out.flush();
    if (!out) {
      fs::remove(tmp, ec);
      if (error) *error = "cannot write " + tmp.string();
      return false;
    }
  }
  fs::rename(tmp, p, ec);
  if (ec) {
    fs::remove(tmp, ec);
    if (error) *error = "cannot rename " + tmp.string() + ": " + ec.message();
    return false;
  }
  return true;
}

bool save_metadata(const Repo& repo, const std::string& appid, const MetadataEdit& edit,
                   std::string* error) {
  if (appid.empty()) {
    if (error) *error = "empty app id";
    return false;
  }
  fs::path p = metadata_path(repo, appid);
  fs::path dir = p.parent_path();
  std::error_code ec;
  fs::create_directories(dir, ec);
  if (ec) {
    if (error) *error = "cannot create " + dir.string() + ": " + ec.message();
    return false;
  }
  if (!directory_writable(dir)) {
    if (error) *error = "metadata directory is not writable: " + dir.string();
    return false;
  }

  std::ostringstream payload;
  payload << "{"
          << "\"Name\":" << json_quote(edit.name) << ','
          << "\"Summary\":" << json_quote(edit.summary) << ','
          << "\"Description\":" << json_quote(edit.description) << ','
          << "\"License\":" << json_quote(edit.license) << ','
          << "\"SourceCode\":" << json_quote(edit.source_code) << ','
          << "\"IssueTracker\":" << json_quote(edit.issue_tracker) << ','
          << "\"WebSite\":" << json_quote(edit.website) << ','
          << "\"AuthorName\":" << json_quote(edit.author_name) << ','
          << "\"versionCode\":" << edit.version_code << ','
          << "\"versionName\":" << json_quote(edit.version_name) << ','
          << "\"Categories\":[";
  for (std::size_t i = 0; i < edit.categories.size(); ++i) {
    if (i > 0) payload << ',';
    payload << json_quote(edit.categories[i]);
  }
  payload << "]}";

  RunOutput r = run_python(kSaveMetadataScript, {p.string(), payload.str()});
  Json j = parse_helper(r, error);
  if (!j.is_object()) return false;
  if (!j.get("ok") || !j.get("ok")->as_bool()) {
    const Json* e = j.get("error");
    if (error) *error = e ? e->as_string() : std::string("metadata helper failed");
    return false;
  }
  return true;
}

bool save_metadata_raw(const Repo& repo, const std::string& appid,
                       const std::string& content, std::string* error) {
  if (appid.empty()) {
    if (error) *error = "empty app id";
    return false;
  }
  fs::path p = metadata_path(repo, appid);
  fs::path dir = p.parent_path();
  std::error_code ec;
  fs::create_directories(dir, ec);
  if (ec) {
    if (error) *error = "cannot create " + dir.string() + ": " + ec.message();
    return false;
  }
  if (!directory_writable(dir)) {
    if (error) *error = "metadata directory is not writable: " + dir.string();
    return false;
  }
  std::string templ = (dir / ".metadata-XXXXXX").string();
  std::vector<char> buf(templ.begin(), templ.end());
  buf.push_back('\0');
  int fd = ::mkstemp(buf.data());
  if (fd < 0) {
    if (error) *error = "cannot create temporary metadata file: " + std::string(std::strerror(errno));
    return false;
  }
  fs::path tmp = buf.data();
  auto cleanup = [&]() {
    if (fd >= 0) {
      ::close(fd);
      fd = -1;
    }
    std::error_code rm_ec;
    fs::remove(tmp, rm_ec);
  };
  std::size_t off = 0;
  while (off < content.size()) {
    ssize_t n = ::write(fd, content.data() + off, content.size() - off);
    if (n < 0) {
      if (errno == EINTR) continue;
      if (error) *error = std::string("cannot write metadata: ") + std::strerror(errno);
      cleanup();
      return false;
    }
    off += static_cast<std::size_t>(n);
  }
  if (::fsync(fd) != 0) {
    if (error) *error = std::string("cannot sync metadata: ") + std::strerror(errno);
    cleanup();
    return false;
  }
  if (::close(fd) != 0) {
    fd = -1;
    if (error) *error = std::string("cannot close metadata: ") + std::strerror(errno);
    cleanup();
    return false;
  }
  fd = -1;

  // Validate the uploaded YAML before replacing the live file.
  RunOutput r = run_python(kMetadataScript, {tmp.string()});
  std::string perr;
  Json j = parse_helper(r, &perr);
  if (!perr.empty()) {
    cleanup();
    if (error) *error = perr;
    return false;
  }
  const Json* ok = j.get("ok");
  if (ok == nullptr || !ok->is_bool() || !ok->boolean) {
    const Json* e = j.get("error");
    std::string msg = e ? e->as_string() : std::string("invalid metadata YAML");
    cleanup();
    if (error) *error = msg;
    return false;
  }
  ::chmod(tmp.c_str(), 0644);
  fs::rename(tmp, p, ec);
  if (ec) {
    cleanup();
    if (error) *error = "cannot rename " + tmp.string() + ": " + ec.message();
    return false;
  }
  return true;
}

}  // namespace frt
