#include "web/controller.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "apk.hpp"
#include "checks.hpp"
#include "config.hpp"
#include "diff.hpp"
#include "i18n.hpp"
#include "json.hpp"
#include "publish.hpp"
#include "release.hpp"
#include "repo_state.hpp"
#include "scan.hpp"
#include "stage.hpp"
#include "web/http.hpp"
#include "yaml.hpp"

#ifndef FRT_VERSION
#define FRT_VERSION "unknown"
#endif

namespace frt::web {
namespace {

constexpr std::size_t kMaxApiJsonBody = 1024 * 1024;
constexpr std::size_t kApiJobLogLimit = 64 * 1024;
constexpr long long kPreviewTtlSeconds = 3600;

std::string lower_ascii(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

std::string iso_time(long long t) {
  std::time_t tt = static_cast<std::time_t>(t);
  std::tm tm{};
  gmtime_r(&tt, &tm);
  char buf[32];
  std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm);
  return buf;
}

long long now_seconds() { return static_cast<long long>(std::time(nullptr)); }

Response make_api_json(int status, const Json& body, const std::string& location = {}) {
  Response r = Response::json(body, status);
  if (!location.empty()) r.headers.emplace_back("Location", location);
  return r;
}

Response api_error(int status, const std::string& code, const std::string& message,
                   Json details = Json{}) {
  Json err = Json::make_object();
  err["code"] = Json::make_string(code);
  err["message"] = Json::make_string(message);
  if (!details.is_null()) err["details"] = std::move(details);
  Json root = Json::make_object();
  root["error"] = std::move(err);
  return make_api_json(status, root);
}

Response method_not_allowed(const char* allow) {
  Response r = api_error(405, "method_not_allowed", "method not allowed");
  r.headers.emplace_back("Allow", allow);
  return r;
}

Json string_array(const std::vector<std::string>& values) {
  Json arr = Json::make_array();
  for (const auto& v : values) arr.push_back(Json::make_string(v));
  return arr;
}

std::vector<std::string> split_path_segments(const std::string& path) {
  std::vector<std::string> out;
  std::size_t pos = 0;
  while (pos <= path.size()) {
    std::size_t slash = path.find('/', pos);
    std::string part =
        path.substr(pos, slash == std::string::npos ? std::string::npos : slash - pos);
    if (!part.empty()) out.push_back(part);
    if (slash == std::string::npos) break;
    pos = slash + 1;
  }
  return out;
}

bool parse_json_body(const Request& req, Json* out, bool allow_empty, Response* error) {
  if (req.body.empty()) {
    if (!allow_empty) {
      *error = api_error(400, "invalid_json", "request body is empty");
      return false;
    }
    *out = Json::make_object();
    return true;
  }
  if (req.body.size() > kMaxApiJsonBody) {
    *error = api_error(413, "request_too_large", "JSON body exceeds 1 MiB");
    return false;
  }
  std::string ct = lower_ascii(req.content_type);
  if (ct.rfind("application/json", 0) != 0) {
    *error = api_error(415, "unsupported_media_type",
                       "Content-Type must be application/json");
    return false;
  }
  std::string perr;
  Json parsed;
  if (!json_parse(req.body, parsed, &perr)) {
    *error = api_error(400, "invalid_json", perr);
    return false;
  }
  if (!parsed.is_object()) {
    *error = api_error(400, "invalid_request", "JSON body must be an object");
    return false;
  }
  *out = std::move(parsed);
  return true;
}

bool json_integer(const Json& v, long long* out) {
  if (!v.is_number() || v.number.empty() || v.number.size() > 20) return false;
  std::size_t i = 0;
  if (v.number[0] == '-') {
    if (v.number.size() == 1) return false;
    i = 1;
  }
  for (; i < v.number.size(); ++i) {
    if (v.number[i] < '0' || v.number[i] > '9') return false;
  }
  errno = 0;
  char* end = nullptr;
  long long parsed = std::strtoll(v.number.c_str(), &end, 10);
  if (errno != 0 || end == nullptr || *end != '\0') return false;
  if (out) *out = parsed;
  return true;
}

bool read_optional_string(const Json& obj, const char* key, std::string* out, Response* error) {
  const Json* v = obj.get(key);
  if (!v) return true;
  if (!v->is_string()) {
    *error = api_error(400, "invalid_argument", std::string("field must be a string: ") + key);
    return false;
  }
  *out = v->as_string();
  return true;
}

bool read_optional_bool(const Json& obj, const char* key, bool* out, Response* error) {
  const Json* v = obj.get(key);
  if (!v) return true;
  if (!v->is_bool()) {
    *error = api_error(400, "invalid_argument", std::string("field must be a boolean: ") + key);
    return false;
  }
  *out = v->as_bool();
  return true;
}

bool read_string_array(const Json& obj, const char* key, bool required,
                       std::vector<std::string>* out, Response* error) {
  const Json* v = obj.get(key);
  if (!v) {
    if (required) {
      *error = api_error(400, "invalid_argument", std::string("missing field: ") + key);
      return false;
    }
    return true;
  }
  if (!v->is_array()) {
    *error = api_error(400, "invalid_argument", std::string("field must be an array: ") + key);
    return false;
  }
  out->clear();
  for (const auto& item : v->items()) {
    if (!item.is_string()) {
      *error = api_error(400, "invalid_argument",
                         std::string("array must contain strings: ") + key);
      return false;
    }
    out->push_back(item.as_string());
  }
  return true;
}

std::string change_name(Change c) {
  switch (c) {
    case Change::Added: return "added";
    case Change::Modified: return "modified";
    case Change::Deleted: return "deleted";
    default: return "unchanged";
  }
}

std::string node_kind_name(ChangeNode::Kind k) {
  switch (k) {
    case ChangeNode::Kind::Repo: return "repo";
    case ChangeNode::Kind::App: return "app";
    case ChangeNode::Kind::Version: return "version";
    case ChangeNode::Kind::File: return "file";
    case ChangeNode::Kind::Metadata: return "metadata";
    case ChangeNode::Kind::Index: return "index";
  }
  return "file";
}

std::string status_name(SetStatus s) {
  switch (s) {
    case SetStatus::New: return "new";
    case SetStatus::Upgrade: return "upgrade";
    case SetStatus::Downgrade: return "downgrade";
    case SetStatus::Same: return "same";
  }
  return "new";
}

Json issue_json(const Issue& issue) {
  Json o = Json::make_object();
  o["severity"] = Json::make_string(issue.sev == Severity::Block
                                        ? "block"
                                        : (issue.sev == Severity::Warn ? "warn" : "ok"));
  o["code"] = Json::make_string(issue.code);
  o["message"] = Json::make_string(issue.msg);
  o["detail"] = Json::make_string(issue.detail);
  o["file"] = Json::make_string(issue.file.string());
  o["suggestion"] = Json::make_string(issue_suggestion(issue));
  return o;
}

Json diff_node_json(const ChangeNode& n) {
  Json o = Json::make_object();
  o["kind"] = Json::make_string(node_kind_name(n.kind));
  o["name"] = Json::make_string(n.name);
  o["meta"] = Json::make_string(n.meta);
  o["change"] = Json::make_string(change_name(n.change));
  Json children = Json::make_array();
  for (const auto& child : n.children) children.push_back(diff_node_json(child));
  o["children"] = std::move(children);
  return o;
}

Json apk_json(const ApkInfo& a) {
  Json o = Json::make_object();
  o["appid"] = Json::make_string(a.package);
  o["package"] = Json::make_string(a.package);
  o["path"] = Json::make_string(a.path.string());
  o["filename"] = Json::make_string(a.path.filename().string());
  o["version_code"] = Json::make_int(a.version_code);
  o["version_name"] = Json::make_string(a.version_name);
  o["label"] = Json::make_string(a.label);
  o["min_sdk"] = Json::make_int(a.min_sdk);
  o["target_sdk"] = Json::make_int(a.target_sdk);
  o["debuggable"] = Json::make_bool(a.debuggable);
  o["test_only"] = Json::make_bool(a.test_only);
  o["abis"] = string_array(a.abis);
  o["signer"] = Json::make_string(a.signer);
  o["signers"] = string_array(a.signers);
  o["signature_ok"] = Json::make_bool(a.signature_ok);
  o["v1_signed"] = Json::make_bool(a.v1_signed);
  o["v2_signed"] = Json::make_bool(a.v2_signed);
  o["v3_signed"] = Json::make_bool(a.v3_signed);
  o["unsigned"] = Json::make_bool(a.unsigned_apk());
  o["size"] = Json::make_uint(a.size);
  o["sha256"] = Json::make_string(a.sha256);
  o["error"] = Json::make_string(a.error);
  o["ok"] = Json::make_bool(a.ok());
  return o;
}

Json metadata_json(const MetadataInfo& m) {
  Json o = Json::make_object();
  o["appid"] = Json::make_string(m.appid);
  o["exists"] = Json::make_bool(m.exists);
  o["ok"] = Json::make_bool(m.ok);
  o["error"] = Json::make_string(m.error);
  o["name"] = Json::make_string(m.get("Name"));
  o["summary"] = Json::make_string(m.get("Summary"));
  o["description"] = Json::make_string(m.get("Description"));
  o["license"] = Json::make_string(m.get("License"));
  auto cats = m.lists.find("Categories");
  o["categories"] =
      cats == m.lists.end() ? Json::make_array() : string_array(cats->second);
  o["source_code"] = Json::make_string(m.get("SourceCode"));
  o["issue_tracker"] = Json::make_string(m.get("IssueTracker"));
  o["website"] = Json::make_string(m.get("WebSite"));
  o["author_name"] = Json::make_string(m.get("AuthorName"));
  long long current = 0;
  const std::string cv = m.get("CurrentVersionCode");
  if (!cv.empty()) {
    char* end = nullptr;
    long long v = std::strtoll(cv.c_str(), &end, 10);
    if (end && *end == '\0') current = v;
  }
  o["current_version_code"] = Json::make_int(current);
  Json builds = Json::make_array();
  for (const auto& b : m.builds) {
    Json bj = Json::make_object();
    bj["version_code"] = Json::make_int(b.version_code);
    bj["version_name"] = Json::make_string(b.version_name);
    bj["disable"] = Json::make_bool(b.disable);
    bj["binary"] = Json::make_bool(b.binary);
    bj["commit"] = Json::make_string(b.commit);
    builds.push_back(std::move(bj));
  }
  o["builds"] = std::move(builds);
  o["allowed_keys"] = string_array(m.allowed_keys);
  return o;
}

Json upload_summary_json(const Upload& u) {
  Json o = Json::make_object();
  o["id"] = Json::make_string(u.id);
  o["created_at"] = Json::make_string(iso_time(u.created));
  o["status"] = Json::make_string(u.status);
  o["error"] = Json::make_string(u.error);
  o["bytes"] = Json::make_uint(u.bytes);
  o["files"] = Json::make_int(static_cast<long long>(u.files.size()));
  o["apks"] = Json::make_int(static_cast<long long>(u.apks.size()));
  return o;
}

Json upload_detail_json(const Upload& u) {
  Json o = upload_summary_json(u);
  Json files = Json::make_array();
  for (const auto& f : u.files) {
    Json fj = Json::make_object();
    fj["name"] = Json::make_string(f.name);
    fj["size"] = Json::make_uint(f.size);
    fj["appid"] = Json::make_string(f.appid);
    fj["version_code"] = Json::make_int(f.version_code);
    fj["version_name"] = Json::make_string(f.version_name);
    fj["error"] = Json::make_string(f.error);
    files.push_back(std::move(fj));
  }
  o["files"] = std::move(files);
  Json apks = Json::make_array();
  for (const auto& a : u.apks) apks.push_back(apk_json(a));
  o["apks"] = std::move(apks);
  return o;
}

Json preview_summary_json(const Preview& pv) {
  Json o = Json::make_object();
  o["id"] = Json::make_string(pv.id);
  o["upload_id"] = Json::make_string(pv.upload_id);
  o["appid"] = Json::make_string(pv.appid);
  o["created_at"] = Json::make_string(iso_time(pv.created));
  o["expires_at"] = Json::make_string(iso_time(pv.created + kPreviewTtlSeconds));
  o["blocked"] = Json::make_bool(pv.blocked);
  o["needs_ack"] = Json::make_bool(pv.needs_ack);
  o["replace"] = Json::make_bool(pv.replace);
  return o;
}

Json preview_json(const Preview& pv) {
  Json o = preview_summary_json(pv);
  o["allow_replace"] = Json::make_bool(pv.allow_replace);
  o["confirm_text"] = Json::make_string(pv.confirm_text);
  o["plan_ok"] = Json::make_bool(pv.plan_ok);
  o["plan_error"] = Json::make_string(pv.plan_error);
  o["warnings"] = string_array(pv.warnings);

  Json issues = Json::make_array();
  for (const auto& issue : pv.ri.issues) issues.push_back(issue_json(issue));
  o["issues"] = std::move(issues);
  Json preflight = Json::make_array();
  for (const auto& issue : pv.ri.preflight) preflight.push_back(issue_json(issue));
  o["preflight"] = std::move(preflight);

  Json checks = Json::make_object();
  checks["blocks"] = Json::make_int(count_issues(pv.ri.issues, Severity::Block) +
                                        count_issues(pv.ri.preflight, Severity::Block));
  checks["warns"] = Json::make_int(count_issues(pv.ri.issues, Severity::Warn) +
                                       count_issues(pv.ri.preflight, Severity::Warn));
  checks["oks"] = Json::make_int(count_issues(pv.ri.issues, Severity::Ok) +
                                     count_issues(pv.ri.preflight, Severity::Ok));
  o["checks"] = std::move(checks);

  Json diff = Json::make_object();
  diff["added"] = Json::make_int(pv.ri.diff.added);
  diff["modified"] = Json::make_int(pv.ri.diff.modified);
  diff["unchanged"] = Json::make_int(pv.ri.diff.unchanged);
  Json tree = Json::make_array();
  for (const auto& root : pv.ri.diff.roots) tree.push_back(diff_node_json(root));
  diff["tree"] = std::move(tree);
  o["diff"] = std::move(diff);

  Json apks = Json::make_array();
  for (const auto& a : pv.ri.apks) apks.push_back(apk_json(a));
  o["apks"] = std::move(apks);

  Json cmds = Json::make_array();
  for (const auto& c : pv.plan.commands) {
    Json cj = Json::make_object();
    cj["display"] = Json::make_string(c.display);
    cj["argv"] = string_array(c.argv);
    cj["destructive"] = Json::make_bool(c.destructive);
    cmds.push_back(std::move(cj));
  }
  o["commands"] = std::move(cmds);

  Json copies = Json::make_array();
  for (const auto& cp : pv.plan.copies) {
    Json cj = Json::make_object();
    cj["src"] = Json::make_string(cp.src.string());
    cj["dst"] = Json::make_string(cp.dst.string());
    cj["appid"] = Json::make_string(cp.appid);
    cj["version_code"] = Json::make_int(cp.version_code);
    copies.push_back(std::move(cj));
  }
  o["copies"] = std::move(copies);
  o["create_metadata"] = string_array(pv.plan.create_metadata);
  Json removals = Json::make_array();
  for (const auto& p : pv.plan.removals) removals.push_back(Json::make_string(p.string()));
  o["removals"] = std::move(removals);
  Json icons = Json::make_array();
  for (const auto& op : pv.plan.icons) {
    Json ij = Json::make_object();
    ij["appid"] = Json::make_string(op.appid);
    ij["src"] = Json::make_string(op.src.string());
    ij["dst"] = Json::make_string(op.dst.string());
    icons.push_back(std::move(ij));
  }
  o["icons"] = std::move(icons);
  o["signs_unsigned"] = Json::make_bool(pv.plan.signs_unsigned);
  o["unsigned_count"] = Json::make_int(pv.plan.unsigned_count);
  o["full_repo_update"] = Json::make_bool(pv.plan.full_repo_update);
  return o;
}

std::string job_state_locked(const Job& job) {
  if (job.running) return "running";
  return job.ok ? "done" : "failed";
}

Json job_result_json(const Job& job) {
  if (job.result_url.empty()) return Json{};
  Json r = Json::make_object();
  r["url"] = Json::make_string(job.result_url);
  if (!job.upload_id.empty()) r["upload_id"] = Json::make_string(job.upload_id);
  return r;
}

Json job_summary_json(const Job& job) {
  Json o = Json::make_object();
  o["id"] = Json::make_string(job.id);
  o["kind"] = Json::make_string(job.kind);
  o["state"] = Json::make_string(job_state_locked(job));
  o["progress"] = Json::make_int(job.progress);
  o["error"] = Json::make_string(job.error);
  o["created_at"] = Json::make_string(iso_time(job.created));
  o["appid"] = Json::make_string(job.appid);
  o["upload_id"] = Json::make_string(job.upload_id);
  Json result = job_result_json(job);
  o["result"] = result.is_null() ? Json::make_null() : std::move(result);
  return o;
}

Json job_json(const Job& job) {
  Json o = job_summary_json(job);
  std::string log = job.log;
  const std::size_t total = log.size();
  bool truncated = false;
  if (log.size() > kApiJobLogLimit) {
    std::size_t start = log.size() - kApiJobLogLimit;
    while (start < log.size() && (static_cast<unsigned char>(log[start]) & 0xc0) == 0x80) ++start;
    log = "…\n" + log.substr(start);
    truncated = true;
  }
  o["log"] = Json::make_string(std::move(log));
  o["log_bytes"] = Json::make_int(static_cast<long long>(total));
  o["log_truncated"] = Json::make_bool(truncated);
  o["rolled_back"] = Json::make_bool(job.rolled_back);
  o["ok"] = Json::make_bool(job.ok);
  Json verify = Json::make_array();
  for (const auto& issue : job.verify) verify.push_back(issue_json(issue));
  o["verify"] = std::move(verify);
  return o;
}

void cleanup_expired_previews_locked(Controller& c, long long now) {
  for (auto it = c.previews_.begin(); it != c.previews_.end();) {
    if (!it->second || now - it->second->created > kPreviewTtlSeconds) {
      it = c.previews_.erase(it);
    } else {
      ++it;
    }
  }
}

std::shared_ptr<Preview> lookup_preview(Controller& c, const std::string& id) {
  std::lock_guard<std::mutex> lock(c.previews_mu_);
  cleanup_expired_previews_locked(c, now_seconds());
  auto it = c.previews_.find(id);
  if (it == c.previews_.end()) return nullptr;
  return it->second;
}

bool app_known(const Controller& c, const Snapshot& snap, const std::string& appid,
               const MetadataInfo& meta, const RepoState& state) {
  if (c.find_set(snap, appid) != nullptr) return true;
  if (meta.exists) return true;
  auto it = state.apps.find(appid);
  return it != state.apps.end();
}

std::vector<ApkInfo> select_app_apks(const Controller& c, const Snapshot& snap,
                                     const std::string& appid) {
  std::vector<ApkInfo> out;
  auto idx = c.apks_for(snap, appid);
  if (idx.empty()) return out;
  out.push_back(snap.apks[idx.front()]);
  return out;
}

Response create_preview_response(Controller& c, const std::vector<ApkInfo>& selected,
                                 const std::string& upload_id, const std::string& appid_hint) {
  if (selected.empty()) {
    return api_error(422, "no_apks_selected", "no APK selected for preview");
  }
  ReleaseInputs ri;
  std::string err;
  if (!build_release_inputs(c.repo_, c.cl_.cfg, selected, &ri, &err)) {
    return api_error(409, "repo_state_invalid", err);
  }
  PlanInput pi;
  pi.repo = c.repo_;
  pi.apks = &ri.apks;
  pi.state = &ri.state;
  pi.metadata = &ri.metadata;
  pi.policy = &c.cl_.cfg.policy;
  pi.update = &c.cl_.cfg.update;
  PublishPlan plan = build_plan(pi);

  auto pv = std::make_shared<Preview>();
  pv->id = c.next_preview_id();
  pv->created = now_seconds();
  pv->upload_id = upload_id;
  pv->appid = appid_hint;
  if (pv->appid.empty() && !ri.apks.empty()) pv->appid = ri.apks.front().package;
  pv->plan_ok = plan.ok;
  pv->plan_error = plan.error;
  pv->allow_replace = c.cl_.cfg.policy.allow_replace;
  pv->confirm_text = c.repo_.name;
  pv->replace = plan.needs_replace;
  pv->needs_ack =
      needs_acknowledgement(ri.issues) || needs_acknowledgement(ri.preflight);
  std::set<std::string> seen_warn;
  auto collect_warnings = [&](const std::vector<Issue>& list) {
    for (const auto& i : list) {
      if (i.sev != Severity::Warn) continue;
      if (seen_warn.insert(i.msg).second) pv->warnings.push_back(i.msg);
    }
  };
  collect_warnings(ri.issues);
  collect_warnings(ri.preflight);
  int blocks = count_issues(ri.issues, Severity::Block) +
               count_issues(ri.preflight, Severity::Block);
  pv->blocked = blocks > 0 || !plan.ok || (plan.needs_replace && !pv->allow_replace);
  pv->ri = std::move(ri);
  pv->plan = std::move(plan);

  Json body = preview_json(*pv);
  {
    std::lock_guard<std::mutex> lock(c.previews_mu_);
    cleanup_expired_previews_locked(c, now_seconds());
    c.previews_[pv->id] = pv;
  }
  return make_api_json(201, body, "/api/v1/previews/" + pv->id);
}

Response create_preview_for_upload(Controller& c, const std::string& upload_id,
                                   const std::vector<std::string>& appids, Response* error) {
  std::shared_ptr<Upload> up;
  {
    std::lock_guard<std::mutex> lock(c.uploads_mu_);
    auto it = c.uploads_.find(upload_id);
    if (it != c.uploads_.end()) up = it->second;
  }
  if (!up) {
    *error = api_error(404, "upload_not_found", "upload not found");
    return {};
  }
  std::vector<ApkInfo> apks;
  std::string status;
  std::string uerr;
  {
    std::lock_guard<std::mutex> lock(up->mu);
    status = up->status;
    uerr = up->error;
    if (status != "ready" && status != "published") {
      if (status == "failed") {
        *error = api_error(422, "upload_failed",
                           uerr.empty() ? "upload contains no usable APKs" : uerr);
      } else {
        *error = api_error(409, "upload_not_ready", "upload is still being scanned");
      }
      return {};
    }
    apks = up->apks;
  }
  if (!appids.empty()) {
    std::set<std::string> want(appids.begin(), appids.end());
    std::vector<ApkInfo> filtered;
    for (const auto& a : apks) {
      if (want.count(a.package)) filtered.push_back(a);
    }
    apks = std::move(filtered);
    if (apks.empty()) {
      *error = api_error(404, "app_not_found", "app not found in upload");
      return {};
    }
  }
  if (apks.empty()) {
    *error = api_error(422, "no_apks_selected", "upload has no APK to preview");
    return {};
  }
  std::string hint;
  if (apks.size() > 0) hint = apks.front().package;
  if (appids.size() == 1) hint = appids.front();
  return create_preview_response(c, apks, upload_id, hint);
}

Response start_rescan_job(Controller& c) {
  std::string code, msg;
  auto job = c.create_job("rescan", "", "", "/api/v1/apps", false, &code, &msg);
  if (!job) return api_error(409, code, msg);
  const std::string job_lang = language_code();
  std::thread([&c, job, job_lang]() {
    set_language_setting(job_lang);
    bool ok = true;
    std::string err;
    try {
      job->append("scanning artifacts\n");
      c.scan();
      int count = 0;
      {
        std::lock_guard<std::mutex> lock(c.snap_mu_);
        count = static_cast<int>(c.sets_.size());
      }
      job->append("scanned " + std::to_string(count) + " app(s)\n");
    } catch (const std::exception& e) {
      ok = false;
      err = e.what();
    } catch (...) {
      ok = false;
      err = "rescan failed";
    }
    if (!ok) job->append(err + "\n");
    std::lock_guard<std::mutex> lock(job->mu);
    job->running = false;
    job->ok = ok;
    job->progress = 100;
    job->error = err;
  }).detach();
  Json o = Json::make_object();
  o["job_id"] = Json::make_string(job->id);
  return make_api_json(202, o, "/api/v1/jobs/" + job->id);
}

std::vector<std::string> split_categories(const std::string& text) {
  std::vector<std::string> out;
  std::string current;
  auto flush = [&]() {
    std::size_t b = 0, e = current.size();
    while (b < e && std::isspace(static_cast<unsigned char>(current[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(current[e - 1]))) --e;
    if (e > b) out.push_back(current.substr(b, e - b));
    current.clear();
  };
  for (char ch : text) {
    if (ch == ',' || ch == '\n') flush();
    else current.push_back(ch);
  }
  flush();
  return out;
}

MetadataEdit edit_from_meta(const MetadataInfo& m) {
  MetadataEdit e;
  e.name = m.get("Name");
  e.summary = m.get("Summary");
  e.description = m.get("Description");
  e.license = m.get("License");
  auto cats = m.lists.find("Categories");
  if (cats != m.lists.end()) e.categories = cats->second;
  e.source_code = m.get("SourceCode");
  e.issue_tracker = m.get("IssueTracker");
  e.website = m.get("WebSite");
  e.author_name = m.get("AuthorName");
  return e;
}

bool apply_metadata_field(const Json& body, const char* key, std::string* dst, Response* error) {
  const Json* v = body.get(key);
  if (!v) return true;
  if (v->is_null()) {
    dst->clear();
    return true;
  }
  if (!v->is_string()) {
    *error = api_error(400, "invalid_argument", std::string("field must be a string: ") + key);
    return false;
  }
  *dst = v->as_string();
  return true;
}

Json repo_list_json(const Controller& c) {
  Json root = Json::make_object();
  root["active"] = Json::make_string(c.repo_.name);
  Json repos = Json::make_array();
  for (const auto& r : c.cl_.cfg.repos) {
    Json rj = Json::make_object();
    rj["name"] = Json::make_string(r.name);
    rj["base"] = Json::make_string(r.base.string());
    rj["default"] = Json::make_bool(!c.cl_.cfg.default_repo.empty() &&
                                    c.cl_.cfg.default_repo == r.name);
    rj["active"] = Json::make_bool(r.name == c.repo_.name);
    RepoState st = load_repo_state(r);
    rj["index_ok"] = Json::make_bool(st.ok);
    rj["exists"] = Json::make_bool(st.exists);
    rj["published_apps"] = Json::make_int(static_cast<long long>(st.apps.size()));
    rj["error"] = Json::make_string(st.ok ? std::string{} : st.error);
    repos.push_back(std::move(rj));
  }
  root["repos"] = std::move(repos);
  return root;
}

Json published_version_json(const PublishedVersion& v) {
  Json o = Json::make_object();
  o["version_code"] = Json::make_int(v.version_code);
  o["version_name"] = Json::make_string(v.version_name);
  o["file_name"] = Json::make_string(v.file_name);
  o["sha256"] = Json::make_string(v.sha256);
  o["size"] = Json::make_uint(v.size);
  o["signer"] = Json::make_string(v.signer);
  o["added"] = Json::make_int(v.added);
  return o;
}

}  // namespace

std::shared_ptr<Upload> Controller::find_upload(const std::string& id) const {
  std::lock_guard<std::mutex> lock(uploads_mu_);
  auto it = uploads_.find(id);
  return it == uploads_.end() ? nullptr : it->second;
}

std::shared_ptr<Preview> Controller::find_preview(const std::string& id) {
  std::lock_guard<std::mutex> lock(previews_mu_);
  cleanup_expired_previews_locked(*this, now_seconds());
  auto it = previews_.find(id);
  return it == previews_.end() ? nullptr : it->second;
}

std::shared_ptr<Upload> Controller::store_upload(const std::vector<const UploadedFile*>& files,
                                                 std::string* error) {
  auto fail = [&](const std::string& msg) -> std::shared_ptr<Upload> {
    if (error) *error = msg;
    return {};
  };
  if (files.empty()) return fail("no file selected");
  if (files.size() > static_cast<std::size_t>(std::max(1, cl_.cfg.web.max_upload_files))) {
    return fail("too many files in upload");
  }
  auto up = std::make_shared<Upload>();
  up->id = next_upload_id();
  up->created = now_seconds();
  up->status = "scanning";
  fs::path dir = upload_root() / up->id;
  std::error_code ec;
  fs::create_directories(dir, ec);
  if (ec) return fail("cannot create upload directory: " + ec.message());
  for (std::size_t i = 0; i < files.size(); ++i) {
    const UploadedFile* f = files[i];
    UploadFileInfo info;
    info.name = f->filename;
    info.field = f->field;
    info.content_type = f->content_type;
    info.size = f->size;
    std::string stored =
        std::to_string(i) + "-" + (f->filename.empty() ? "file" : f->filename);
    fs::path dst = dir / stored;
    fs::copy_file(f->path, dst, fs::copy_options::overwrite_existing, ec);
    if (ec) {
      std::error_code rm_ec;
      fs::remove_all(dir, rm_ec);
      return fail("cannot store uploaded file: " + ec.message());
    }
    info.path = dst;
    up->bytes += f->size;
    up->files.push_back(std::move(info));
  }
  {
    std::lock_guard<std::mutex> lock(uploads_mu_);
    uploads_[up->id] = up;
  }
  return up;
}

std::shared_ptr<Job> Controller::start_upload_scan(std::shared_ptr<Upload> up,
                                                   const std::string& result_url) {
  if (!up) return nullptr;
  std::string code, msg;
  auto job = create_job("upload", "", up->id, result_url, false, &code, &msg);
  if (!job) return nullptr;
  const std::string job_lang = language_code();
  std::thread([up, job, job_lang]() {
    set_language_setting(job_lang);
    bool ok = false;
    std::string err;
    try {
      job->append("scanning " + std::to_string(up->files.size()) + " file(s)\n");
      for (std::size_t i = 0; i < up->files.size(); ++i) {
        fs::path path;
        {
          std::lock_guard<std::mutex> lock(up->mu);
          path = up->files[i].path;
        }
        ApkInfo apk = read_apk(path, true);
        job->append((apk.ok() ? "ok: " : "failed: ") + path.filename().string() + "\n");
        if (!apk.ok() && !apk.error.empty()) job->append("  " + apk.error + "\n");
        {
          std::lock_guard<std::mutex> lock(up->mu);
          if (i < up->files.size()) {
            if (apk.ok()) {
              up->files[i].appid = apk.package;
              up->files[i].version_code = apk.version_code;
              up->files[i].version_name = apk.version_name;
            } else {
              up->files[i].error = apk.error.empty() ? "not a valid APK" : apk.error;
            }
          }
          if (apk.ok()) up->apks.push_back(std::move(apk));
        }
      }
      {
        std::lock_guard<std::mutex> lock(up->mu);
        if (up->apks.empty()) {
          up->status = "failed";
          up->error = "upload contains no usable APKs";
          for (const auto& f : up->files) {
            if (!f.error.empty()) {
              up->error = f.error;
              break;
            }
          }
          err = up->error;
        } else {
          up->status = "ready";
          ok = true;
        }
      }
    } catch (const std::exception& e) {
      ok = false;
      err = e.what();
    } catch (...) {
      ok = false;
      err = "upload scan failed";
    }
    if (!ok) {
      if (err.empty()) err = "upload scan failed";
      {
        std::lock_guard<std::mutex> lock(up->mu);
        if (up->status == "scanning") {
          up->status = "failed";
          up->error = err;
        }
      }
      job->append(err + "\n");
    }
    std::lock_guard<std::mutex> lock(job->mu);
    job->running = false;
    job->ok = ok;
    job->progress = 100;
    job->error = ok ? std::string{} : err;
  }).detach();
  return job;
}

std::shared_ptr<Preview> Controller::make_preview(const std::vector<ApkInfo>& selected,
                                                  const std::string& upload_id,
                                                  const std::string& appid_hint,
                                                  std::string* error) {
  if (selected.empty()) {
    if (error) *error = "no APK selected for preview";
    return {};
  }
  ReleaseInputs ri;
  std::string err;
  if (!build_release_inputs(repo_, cl_.cfg, selected, &ri, &err)) {
    if (error) *error = err;
    return {};
  }
  PlanInput pi;
  pi.repo = repo_;
  pi.apks = &ri.apks;
  pi.state = &ri.state;
  pi.metadata = &ri.metadata;
  pi.policy = &cl_.cfg.policy;
  pi.update = &cl_.cfg.update;
  PublishPlan plan = build_plan(pi);

  auto pv = std::make_shared<Preview>();
  pv->id = next_preview_id();
  pv->created = now_seconds();
  pv->upload_id = upload_id;
  pv->appid = appid_hint;
  if (pv->appid.empty() && !ri.apks.empty()) pv->appid = ri.apks.front().package;
  pv->plan_ok = plan.ok;
  pv->plan_error = plan.error;
  pv->allow_replace = cl_.cfg.policy.allow_replace;
  pv->confirm_text = repo_.name;
  pv->replace = plan.needs_replace;
  pv->needs_ack = needs_acknowledgement(ri.issues) || needs_acknowledgement(ri.preflight);
  std::set<std::string> seen_warn;
  auto collect_warnings = [&](const std::vector<Issue>& list) {
    for (const auto& i : list) {
      if (i.sev != Severity::Warn) continue;
      if (seen_warn.insert(i.msg).second) pv->warnings.push_back(i.msg);
    }
  };
  collect_warnings(ri.issues);
  collect_warnings(ri.preflight);
  const int blocks =
      count_issues(ri.issues, Severity::Block) + count_issues(ri.preflight, Severity::Block);
  pv->blocked = blocks > 0 || !plan.ok || (plan.needs_replace && !pv->allow_replace);
  pv->ri = std::move(ri);
  pv->plan = std::move(plan);
  {
    std::lock_guard<std::mutex> lock(previews_mu_);
    cleanup_expired_previews_locked(*this, now_seconds());
    previews_[pv->id] = pv;
  }
  return pv;
}

Response Controller::handle_api(const Request& req) {
  if (req.parse_status != 0) {
    return api_error(req.parse_status,
                     req.parse_code.empty() ? "bad_request" : req.parse_code,
                     req.parse_error.empty() ? "bad request" : req.parse_error);
  }
  static const std::string kPrefix = "/api/v1";
  if (req.path.rfind(kPrefix, 0) != 0 ||
      (req.path.size() > kPrefix.size() && req.path[kPrefix.size()] != '/')) {
    return api_error(404, "not_found", "unknown endpoint");
  }
  std::string path = req.path.substr(kPrefix.size());
  std::vector<std::string> seg = split_path_segments(path);
  const std::string& method = req.method;
  const bool is_get = method == "GET";
  const bool is_post = method == "POST";
  const bool is_put = method == "PUT";

  // ---- info / health ------------------------------------------------------
  if (seg.empty() || (seg.size() == 1 && seg[0] == "info")) {
    if (!is_get) return method_not_allowed("GET");
    Json o = Json::make_object();
    o["name"] = Json::make_string("fdroid-repo-tool");
    o["version"] = Json::make_string(FRT_VERSION);
    o["api_version"] = Json::make_int(1);
    o["features"] = string_array({"publish", "upload", "metadata", "preview"});
    Json limits = Json::make_object();
    limits["max_upload_bytes"] = Json::make_uint(max_upload_bytes());
    limits["max_json_bytes"] = Json::make_int(static_cast<long long>(kMaxApiJsonBody));
    limits["max_files"] = Json::make_int(
        static_cast<long long>(std::max(1, cl_.cfg.web.max_upload_files)));
    o["limits"] = std::move(limits);
    Json repo = Json::make_object();
    repo["name"] = Json::make_string(repo_.name);
    repo["base"] = Json::make_string(repo_.base.string());
    repo["artifacts"] = Json::make_string(artifacts_.string());
    o["repo"] = std::move(repo);
    return make_api_json(200, o);
  }
  if (seg.size() == 1 && seg[0] == "health") {
    if (!is_get) return method_not_allowed("GET");
    Json o = Json::make_object();
    o["ok"] = Json::make_bool(true);
    return make_api_json(200, o);
  }
  if (seg.size() == 1 && seg[0] == "repos") {
    if (!is_get) return method_not_allowed("GET");
    return make_api_json(200, repo_list_json(*this));
  }
  if (seg.size() == 1 && seg[0] == "rescan") {
    if (!is_post) return method_not_allowed("POST");
    return start_rescan_job(*this);
  }

  // ---- apps ---------------------------------------------------------------
  if (seg.size() == 1 && seg[0] == "apps") {
    if (!is_get) return method_not_allowed("GET");
    if (req.param("rescan") == "1") scan();
    Snapshot snap = snapshot();
    RepoState state = load_repo_state(repo_);
    std::vector<std::string> ids;
    for (const auto& s : snap.sets) ids.push_back(s.appid);
    auto meta = load_metadata_for(repo_, ids);
    Json arr = Json::make_array();
    for (const auto& s : snap.sets) {
      auto it = meta.find(s.appid);
      const MetadataInfo* m = it == meta.end() ? nullptr : &it->second;
      const ApkInfo* apk = newest_apk(snap, s.appid);
      Json o = Json::make_object();
      o["appid"] = Json::make_string(s.appid);
      std::string name;
      if (m != nullptr) name = m->display_name();
      if (name.empty() && apk != nullptr) name = apk->label;
      if (name.empty()) name = s.appid;
      o["name"] = Json::make_string(name);
      o["version_code"] = Json::make_int(s.newest_version_code);
      o["version_name"] = Json::make_string(s.newest_version_name);
      o["status"] = Json::make_string(status_name(compare_with_repo(s, snap.apks, state)));
      o["has_metadata"] = Json::make_bool(m != nullptr && m->exists);
      o["metadata_ok"] = Json::make_bool(m != nullptr && m->ok);
      o["apk_ok"] = Json::make_bool(apk != nullptr && apk->ok());
      if (apk != nullptr) {
        o["apk_path"] = Json::make_string(apk->path.string());
        o["apk_filename"] = Json::make_string(apk->path.filename().string());
        o["apk_size"] = Json::make_uint(apk->size);
        o["sha256"] = Json::make_string(apk->sha256);
        o["signer"] = Json::make_string(apk->signer);
        o["unsigned"] = Json::make_bool(apk->unsigned_apk());
        o["error"] = Json::make_string(apk->error);
      }
      o["apk_count"] = Json::make_int(static_cast<long long>(s.apks.size()));
      bool published = false;
      long long latest_pub = 0;
      if (state.ok) {
        auto pit = state.apps.find(s.appid);
        if (pit != state.apps.end() && !pit->second.versions.empty()) {
          published = true;
          for (const auto& [vc, v] : pit->second.versions) {
            (void)v;
            if (vc > latest_pub) latest_pub = vc;
          }
        }
      }
      o["published"] = Json::make_bool(published);
      o["latest_published_version_code"] = Json::make_int(latest_pub);
      arr.push_back(std::move(o));
    }
    Json root = Json::make_object();
    root["repo"] = Json::make_string(repo_.name);
    root["apps"] = std::move(arr);
    return make_api_json(200, root);
  }
  if (seg.size() >= 2 && seg[0] == "apps") {
    const std::string appid = seg[1];
    if (!is_valid_appid(appid)) {
      return api_error(400, "invalid_argument", "invalid appid: " + appid);
    }
    if (seg.size() == 2) {
      if (!is_get) return method_not_allowed("GET");
      Snapshot snap = snapshot();
      RepoState state = load_repo_state(repo_);
      MetadataInfo meta = load_metadata(repo_, appid);
      if (!app_known(*this, snap, appid, meta, state)) {
        return api_error(404, "app_not_found", "app not found: " + appid);
      }
      const AppSet* set = find_set(snap, appid);
      const ApkInfo* newest = newest_apk(snap, appid);
      Json o = Json::make_object();
      o["appid"] = Json::make_string(appid);
      std::string name = meta.display_name();
      if (name.empty() && newest != nullptr) name = newest->label;
      if (name.empty()) name = appid;
      o["name"] = Json::make_string(name);
      o["has_metadata"] = Json::make_bool(meta.exists);
      o["metadata_ok"] = Json::make_bool(meta.ok);
      o["metadata_error"] = Json::make_string(meta.error);
      o["metadata"] = metadata_json(meta);
      o["status"] = Json::make_string(set != nullptr
                                         ? status_name(compare_with_repo(*set, snap.apks, state))
                                         : "published");
      Json apks = Json::make_array();
      for (std::size_t idx : apks_for(snap, appid)) apks.push_back(apk_json(snap.apks[idx]));
      o["apks"] = std::move(apks);
      Json published = Json::make_array();
      long long latest_pub = 0;
      if (state.ok) {
        auto it = state.apps.find(appid);
        if (it != state.apps.end()) {
          std::vector<const PublishedVersion*> versions;
          for (const auto& [vc, v] : it->second.versions) {
            versions.push_back(&v);
            if (vc > latest_pub) latest_pub = vc;
          }
          std::sort(versions.begin(), versions.end(), [](const auto* a, const auto* b) {
            return a->version_code > b->version_code;
          });
          for (const auto* v : versions) published.push_back(published_version_json(*v));
        }
      }
      o["published"] = std::move(published);
      o["latest_published_version_code"] = Json::make_int(latest_pub);
      return make_api_json(200, o);
    }
    if (seg.size() == 3 && seg[2] == "previews") {
      if (!is_post) return method_not_allowed("POST");
      Json body;
      Response err;
      if (!parse_json_body(req, &body, true, &err)) return err;
      long long want_vc = 0;
      if (const Json* vc = body.get("version_code")) {
        if (!json_integer(*vc, &want_vc) || want_vc <= 0) {
          return api_error(400, "invalid_argument",
                           "field must be a positive integer: version_code");
        }
      }
      Snapshot snap = snapshot();
      auto idx = apks_for(snap, appid);
      std::vector<ApkInfo> selected;
      if (idx.empty()) {
        return api_error(404, "app_not_found", "app not found: " + appid);
      }
      if (want_vc > 0) {
        for (std::size_t i : idx) {
          if (snap.apks[i].version_code == want_vc) {
            selected.push_back(snap.apks[i]);
            break;
          }
        }
        if (selected.empty()) {
          return api_error(404, "version_not_found", "version not found: " + appid);
        }
      } else {
        selected.push_back(snap.apks[idx.front()]);
      }
      return create_preview_response(*this, selected, "", appid);
    }
    if (seg.size() == 3 && seg[2] == "metadata") {
      if (!is_get && !is_put && !is_post) return method_not_allowed("GET, PUT, POST");
      if (is_post) {
        std::string ct = lower_ascii(req.content_type);
        if (ct.rfind("multipart/form-data", 0) != 0) {
          return api_error(415, "unsupported_media_type",
                           "Content-Type must be multipart/form-data");
        }
        const UploadedFile* chosen = nullptr;
        int matches = 0;
        for (const auto& f : req.files) {
          if (f.field == "file" || f.field == "files") {
            chosen = &f;
            ++matches;
          }
        }
        if (matches == 0 || chosen == nullptr) {
          return api_error(400, "no_files", "no metadata file selected");
        }
        if (matches > 1) {
          return api_error(400, "invalid_argument", "exactly one metadata file is required");
        }
        if (chosen->size > kMaxApiJsonBody) {
          return api_error(413, "metadata_too_large", "metadata file exceeds 1 MiB");
        }
        Snapshot snap = snapshot();
        RepoState state = load_repo_state(repo_);
        MetadataInfo meta = load_metadata(repo_, appid);
        if (!app_known(*this, snap, appid, meta, state)) {
          return api_error(404, "app_not_found", "app not found: " + appid);
        }
        std::ifstream in(chosen->path, std::ios::binary);
        if (!in) {
          return api_error(400, "bad_request", "cannot open uploaded metadata file");
        }
        std::ostringstream ss;
        ss << in.rdbuf();
        std::string content = ss.str();
        std::string err;
        bool ok = false;
        {
          std::lock_guard<std::mutex> lock(metadata_mu_);
          ok = save_metadata_raw(repo_, appid, content, &err);
        }
        if (!ok) {
          if (err.rfind("cannot ", 0) == 0 || err.rfind("metadata directory", 0) == 0) {
            return api_error(500, "metadata_save_failed", err);
          }
          return api_error(400, "invalid_metadata", err);
        }
        MetadataInfo after = load_metadata(repo_, appid);
        return make_api_json(200, metadata_json(after));
      }
      if (is_get) {
        Snapshot snap = snapshot();
        RepoState state = load_repo_state(repo_);
        MetadataInfo meta = load_metadata(repo_, appid);
        if (!app_known(*this, snap, appid, meta, state)) {
          return api_error(404, "app_not_found", "app not found: " + appid);
        }
        return make_api_json(200, metadata_json(meta));
      }
      // PUT: JSON body with editable metadata fields.
      Json body;
      Response err;
      if (!parse_json_body(req, &body, false, &err)) return err;
      Snapshot snap = snapshot();
      RepoState state = load_repo_state(repo_);
      MetadataInfo existing = load_metadata(repo_, appid);
      if (!app_known(*this, snap, appid, existing, state)) {
        return api_error(404, "app_not_found", "app not found: " + appid);
      }
      MetadataEdit edit = edit_from_meta(existing);
      if (!apply_metadata_field(body, "name", &edit.name, &err) ||
          !apply_metadata_field(body, "summary", &edit.summary, &err) ||
          !apply_metadata_field(body, "description", &edit.description, &err) ||
          !apply_metadata_field(body, "license", &edit.license, &err) ||
          !apply_metadata_field(body, "source_code", &edit.source_code, &err) ||
          !apply_metadata_field(body, "issue_tracker", &edit.issue_tracker, &err) ||
          !apply_metadata_field(body, "website", &edit.website, &err) ||
          !apply_metadata_field(body, "author_name", &edit.author_name, &err)) {
        return err;
      }
      if (const Json* cats = body.get("categories")) {
        if (cats->is_null()) {
          edit.categories.clear();
        } else if (cats->is_array()) {
          edit.categories.clear();
          for (const auto& item : cats->items()) {
            if (!item.is_string()) {
              return api_error(400, "invalid_argument",
                               "field must be an array of strings: categories");
            }
            edit.categories.push_back(item.as_string());
          }
        } else if (cats->is_string()) {
          edit.categories = split_categories(cats->as_string());
        } else {
          return api_error(400, "invalid_argument",
                           "field must be an array of strings or a string: categories");
        }
      }
      bool set_build = false;
      if (const Json* vc = body.get("version_code")) {
        long long parsed_vc = 0;
        if (!json_integer(*vc, &parsed_vc) || parsed_vc < 0) {
          return api_error(400, "invalid_argument",
                           "field must be a non-negative integer: version_code");
        }
        edit.version_code = parsed_vc;
        if (edit.version_code > 0) set_build = true;
      }
      const bool has_version_name = body.get("version_name") != nullptr;
      if (!read_optional_string(body, "version_name", &edit.version_name, &err)) return err;
      if (!set_build && has_version_name && existing.exists) {
        long long target = 0;
        const std::string current = existing.get("CurrentVersionCode");
        if (!current.empty()) {
          try {
            std::size_t pos = 0;
            long long v = std::stoll(current, &pos);
            if (pos == current.size() && v > 0) target = v;
          } catch (...) {
          }
        }
        if (target <= 0) {
          for (const auto& b : existing.builds) {
            if (b.version_code > target) target = b.version_code;
          }
        }
        if (target > 0) {
          edit.version_code = target;
          set_build = true;
        }
      }
      if (!set_build && !existing.exists) {
        if (const ApkInfo* apk = newest_apk(snap, appid)) {
          edit.version_code = apk->version_code;
          if (edit.version_name.empty()) edit.version_name = apk->version_name;
        }
      } else if (!set_build && has_version_name) {
        if (const ApkInfo* apk = newest_apk(snap, appid)) {
          edit.version_code = apk->version_code;
          set_build = true;
        }
      }
      edit.description = [](std::string s) {
        std::string out;
        for (std::size_t i = 0; i < s.size(); ++i) {
          if (s[i] == '\r') {
            if (i + 1 < s.size() && s[i + 1] == '\n') continue;
            out.push_back('\n');
          } else {
            out.push_back(s[i]);
          }
        }
        return out;
      }(edit.description);
      std::string save_err;
      bool ok = false;
      {
        std::lock_guard<std::mutex> lock(metadata_mu_);
        ok = save_metadata(repo_, appid, edit, &save_err);
      }
      if (!ok) {
        return api_error(500, "metadata_save_failed", save_err);
      }
      MetadataInfo after = load_metadata(repo_, appid);
      return make_api_json(200, metadata_json(after));
    }
    return api_error(404, "not_found", "unknown endpoint");
  }

  // ---- uploads ------------------------------------------------------------
  if (seg.size() == 1 && seg[0] == "uploads") {
    if (is_get) {
      std::vector<std::shared_ptr<Upload>> list;
      {
        std::lock_guard<std::mutex> lock(uploads_mu_);
        for (const auto& [id, up] : uploads_) {
          (void)id;
          if (up) list.push_back(up);
        }
      }
      std::sort(list.begin(), list.end(), [](const auto& a, const auto& b) {
        if (a->created != b->created) return a->created > b->created;
        return a->id > b->id;
      });
      Json arr = Json::make_array();
      for (const auto& up : list) {
        std::lock_guard<std::mutex> lock(up->mu);
        arr.push_back(upload_summary_json(*up));
      }
      Json root = Json::make_object();
      root["uploads"] = std::move(arr);
      return make_api_json(200, root);
    }
    if (!is_post) return method_not_allowed("GET, POST");
    std::string ct = lower_ascii(req.content_type);
    if (ct.rfind("multipart/form-data", 0) != 0) {
      return api_error(415, "unsupported_media_type",
                       "Content-Type must be multipart/form-data");
    }
    std::vector<const UploadedFile*> files;
    for (const auto& f : req.files) {
      if (f.field == "files") files.push_back(&f);
    }
    if (files.empty()) {
      return api_error(400, "no_files", "no file selected");
    }
    if (files.size() > static_cast<std::size_t>(std::max(1, cl_.cfg.web.max_upload_files))) {
      return api_error(400, "too_many_files", "too many files in upload");
    }
    std::shared_ptr<Upload> up = std::make_shared<Upload>();
    up->id = next_upload_id();
    up->created = now_seconds();
    up->status = "scanning";
    fs::path dir = upload_root() / up->id;
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) {
      return api_error(500, "upload_store_failed",
                       "cannot create upload directory: " + ec.message());
    }
    for (std::size_t i = 0; i < files.size(); ++i) {
      const UploadedFile* f = files[i];
      UploadFileInfo info;
      info.name = f->filename;
      info.field = f->field;
      info.content_type = f->content_type;
      info.size = f->size;
      std::string stored = std::to_string(i) + "-" + (f->filename.empty() ? "file" : f->filename);
      fs::path dst = dir / stored;
      fs::copy_file(f->path, dst, fs::copy_options::overwrite_existing, ec);
      if (ec) {
        std::error_code rm_ec;
        fs::remove_all(dir, rm_ec);
        return api_error(500, "upload_store_failed",
                         "cannot store uploaded file: " + ec.message());
      }
      info.path = dst;
      up->bytes += f->size;
      up->files.push_back(std::move(info));
    }
    {
      std::lock_guard<std::mutex> lock(uploads_mu_);
      uploads_[up->id] = up;
    }
    std::string code, msg;
    auto job = create_job("upload", "", up->id, "/api/v1/uploads/" + up->id, false, &code, &msg);
    if (!job) {
      {
        std::lock_guard<std::mutex> lock(uploads_mu_);
        uploads_.erase(up->id);
      }
      std::error_code rm_ec;
      fs::remove_all(dir, rm_ec);
      return api_error(500, code.empty() ? "internal_error" : code,
                       msg.empty() ? "cannot create upload job" : msg);
    }
    const std::string upload_job_lang = language_code();
    std::thread([up, job, upload_job_lang]() {
      set_language_setting(upload_job_lang);
      bool ok = false;
      std::string err;
      try {
        job->append("scanning " + std::to_string(up->files.size()) + " file(s)\n");
        for (std::size_t i = 0; i < up->files.size(); ++i) {
          fs::path path;
          {
            std::lock_guard<std::mutex> lock(up->mu);
            path = up->files[i].path;
          }
          ApkInfo apk = read_apk(path, true);
          job->append((apk.ok() ? "ok: " : "failed: ") + path.filename().string() + "\n");
          if (!apk.ok() && !apk.error.empty()) job->append("  " + apk.error + "\n");
          std::lock_guard<std::mutex> lock(up->mu);
          if (i < up->files.size()) {
            if (apk.ok()) {
              up->files[i].appid = apk.package;
              up->files[i].version_code = apk.version_code;
              up->files[i].version_name = apk.version_name;
            } else {
              up->files[i].error = apk.error.empty() ? "not a valid APK" : apk.error;
            }
          }
          if (apk.ok()) up->apks.push_back(std::move(apk));
        }
        {
          std::lock_guard<std::mutex> lock(up->mu);
          if (up->apks.empty()) {
            up->status = "failed";
            up->error = "upload contains no usable APKs";
            for (const auto& f : up->files) {
              if (!f.error.empty()) {
                up->error = f.error;
                break;
              }
            }
            err = up->error;
          } else {
            up->status = "ready";
            ok = true;
          }
        }
      } catch (const std::exception& e) {
        ok = false;
        err = e.what();
      } catch (...) {
        ok = false;
        err = "upload scan failed";
      }
      if (!ok) {
        if (err.empty()) err = "upload scan failed";
        {
          std::lock_guard<std::mutex> lock(up->mu);
          if (up->status == "scanning") {
            up->status = "failed";
            up->error = err;
          }
        }
        job->append(err + "\n");
      }
      std::lock_guard<std::mutex> lock(job->mu);
      job->running = false;
      job->ok = ok;
      job->progress = 100;
      job->error = ok ? std::string{} : err;
    }).detach();
    Json o = Json::make_object();
    o["upload_id"] = Json::make_string(up->id);
    o["job_id"] = Json::make_string(job->id);
    o["status"] = Json::make_string("scanning");
    return make_api_json(202, o, "/api/v1/jobs/" + job->id);
  }
  if (seg.size() >= 2 && seg[0] == "uploads") {
    std::shared_ptr<Upload> up;
    {
      std::lock_guard<std::mutex> lock(uploads_mu_);
      auto it = uploads_.find(seg[1]);
      if (it != uploads_.end()) up = it->second;
    }
    if (seg.size() == 2) {
      if (!is_get) return method_not_allowed("GET");
      if (!up) return api_error(404, "upload_not_found", "upload not found");
      std::lock_guard<std::mutex> lock(up->mu);
      return make_api_json(200, upload_detail_json(*up));
    }
    if (seg.size() == 3 && seg[2] == "previews") {
      if (!is_post) return method_not_allowed("POST");
      if (!up) return api_error(404, "upload_not_found", "upload not found");
      Json body;
      Response err;
      if (!parse_json_body(req, &body, true, &err)) return err;
      std::vector<std::string> appids;
      if (!read_string_array(body, "appids", false, &appids, &err)) return err;
      std::string one;
      if (!read_optional_string(body, "appid", &one, &err)) return err;
      if (!one.empty() && appids.empty()) appids.push_back(one);
      return create_preview_for_upload(*this, seg[1], appids, &err);
    }
    return api_error(404, "not_found", "unknown endpoint");
  }

  // ---- previews -----------------------------------------------------------
  if (seg.size() == 1 && seg[0] == "previews") {
    if (is_get) {
      std::vector<std::shared_ptr<Preview>> list;
      {
        std::lock_guard<std::mutex> lock(previews_mu_);
        cleanup_expired_previews_locked(*this, now_seconds());
        for (const auto& [id, pv] : previews_) {
          (void)id;
          if (pv) list.push_back(pv);
        }
      }
      std::sort(list.begin(), list.end(), [](const auto& a, const auto& b) {
        if (a->created != b->created) return a->created > b->created;
        return a->id > b->id;
      });
      Json arr = Json::make_array();
      for (const auto& pv : list) {
        std::lock_guard<std::mutex> lock(pv->mu);
        arr.push_back(preview_summary_json(*pv));
      }
      Json root = Json::make_object();
      root["previews"] = std::move(arr);
      return make_api_json(200, root);
    }
    if (!is_post) return method_not_allowed("GET, POST");
    Json body;
    Response err;
    if (!parse_json_body(req, &body, true, &err)) return err;
    std::string upload_id;
    if (!read_optional_string(body, "upload_id", &upload_id, &err)) return err;
    std::vector<std::string> appids;
    if (!read_string_array(body, "appids", false, &appids, &err)) return err;
    std::string one;
    if (!read_optional_string(body, "appid", &one, &err)) return err;
    if (!one.empty() && appids.empty()) appids.push_back(one);
    if (!upload_id.empty()) {
      return create_preview_for_upload(*this, upload_id, appids, &err);
    }
    if (appids.empty()) {
      return api_error(400, "invalid_argument", "missing field: appid, appids or upload_id");
    }
    Snapshot snap = snapshot();
    std::vector<ApkInfo> selected;
    for (const auto& id : appids) {
      if (!is_valid_appid(id)) {
        return api_error(400, "invalid_argument", "invalid appid: " + id);
      }
      auto apks = select_app_apks(*this, snap, id);
      if (apks.empty()) {
        return api_error(404, "app_not_found", "app not found: " + id);
      }
      selected.push_back(apks.front());
    }
    std::string hint = appids.size() == 1 ? appids.front() : std::string{};
    return create_preview_response(*this, selected, "", hint);
  }
  if (seg.size() == 2 && seg[0] == "previews") {
    if (!is_get) return method_not_allowed("GET");
    auto pv = lookup_preview(*this, seg[1]);
    if (!pv) {
      return api_error(404, "preview_not_found", "preview not found or expired");
    }
    std::lock_guard<std::mutex> lock(pv->mu);
    return make_api_json(200, preview_json(*pv));
  }
  if (seg.size() == 3 && seg[0] == "previews" && seg[2] == "publish") {
    if (!is_post) return method_not_allowed("POST");
    Json body;
    Response err;
    if (!parse_json_body(req, &body, true, &err)) return err;
    bool ack = false;
    if (!read_optional_bool(body, "ack", &ack, &err)) return err;
    std::string typed;
    if (!read_optional_string(body, "typed", &typed, &err)) return err;

    std::shared_ptr<Preview> pv;
    std::shared_ptr<Job> job;
    const long long now = now_seconds();
    {
      std::lock_guard<std::mutex> lock(previews_mu_);
      cleanup_expired_previews_locked(*this, now);
      auto it = previews_.find(seg[1]);
      if (it == previews_.end()) {
        return api_error(404, "preview_not_found", "preview not found or expired");
      }
      pv = it->second;
      if (pv->blocked) {
        Json details = Json::make_object();
        details["preview_id"] = Json::make_string(pv->id);
        return api_error(409, "preview_blocked", "preview is blocked", std::move(details));
      }
      if (pv->needs_ack && !ack) {
        return api_error(422, "ack_required", "warnings need acknowledgement");
      }
      if (pv->replace && typed != repo_.name) {
        Json details = Json::make_object();
        details["required"] = Json::make_string(repo_.name);
        return api_error(422, "confirmation_required",
                         "same-version replacement requires typing the repository name",
                         std::move(details));
      }
      // Keep the preview map locked until the job exists so two concurrent
      // publish calls cannot both consume the same preview.  A busy server
      // must leave the preview un-consumed.
      std::string code, msg;
      job = create_job("publish", pv->appid, pv->upload_id,
                       pv->upload_id.empty() ? std::string{}
                                             : "/api/v1/uploads/" + pv->upload_id,
                       true, &code, &msg);
      if (!job) {
        return api_error(409, code.empty() ? "publish_in_progress" : code,
                         msg.empty() ? "another publish job is already running" : msg);
      }
      previews_.erase(it);
    }

    Repo repo = repo_;
    Config cfg = cl_.cfg;
    FdroidConfig conf = pv->ri.conf;
    RepoState state = pv->ri.state;
    auto metadata = pv->ri.metadata;
    auto apks = pv->ri.apks;
    std::shared_ptr<Upload> up;
    if (!pv->upload_id.empty()) {
      std::lock_guard<std::mutex> lock(uploads_mu_);
      auto it = uploads_.find(pv->upload_id);
      if (it != uploads_.end()) up = it->second;
    }
    const std::string upload_id = pv->upload_id;
    const std::string publish_job_lang = language_code();
    std::thread([job, repo, cfg, conf, state, metadata, apks, up, publish_job_lang]() mutable {
      set_language_setting(publish_job_lang);
      PublishOutcome outcome;
      try {
        auto sink = [&job](std::string_view text) { job->append(text); };
        outcome = publish_selected(repo, cfg, conf, state, metadata, apks, sink);
      } catch (const std::exception& e) {
        outcome.ok = false;
        outcome.error = e.what();
      } catch (...) {
        outcome.ok = false;
        outcome.error = "publish failed";
      }
      if (up) {
        std::lock_guard<std::mutex> lock(up->mu);
        if (outcome.ok) up->status = "published";
      }
      if (!outcome.ok && outcome.error.empty()) outcome.error = tr("web.job_failed");
      if (!outcome.ok) job->append(outcome.error + "\n");
      std::lock_guard<std::mutex> lock(job->mu);
      job->running = false;
      job->ok = outcome.ok;
      job->progress = 100;
      job->rolled_back = outcome.rolled_back;
      job->error = outcome.error;
      job->verify = outcome.verify;
    }).detach();

    Json o = Json::make_object();
    o["job_id"] = Json::make_string(job->id);
    o["upload_id"] = Json::make_string(upload_id);
    o["preview_id"] = Json::make_string(seg[1]);
    return make_api_json(202, o, "/api/v1/jobs/" + job->id);
  }

  // ---- jobs ---------------------------------------------------------------
  if (seg.size() == 1 && seg[0] == "jobs") {
    if (!is_get) return method_not_allowed("GET");
    std::vector<std::shared_ptr<Job>> list;
    {
      std::lock_guard<std::mutex> lock(jobs_mu_);
      for (const auto& [id, job] : jobs_) {
        (void)id;
        if (job) list.push_back(job);
      }
    }
    std::sort(list.begin(), list.end(), [](const auto& a, const auto& b) {
      if (a->created != b->created) return a->created > b->created;
      return a->id > b->id;
    });
    Json arr = Json::make_array();
    for (const auto& job : list) {
      std::lock_guard<std::mutex> lock(job->mu);
      arr.push_back(job_summary_json(*job));
    }
    Json root = Json::make_object();
    root["jobs"] = std::move(arr);
    return make_api_json(200, root);
  }
  if (seg.size() == 2 && seg[0] == "jobs") {
    if (!is_get) return method_not_allowed("GET");
    auto job = find_job(seg[1]);
    if (!job) return api_error(404, "job_not_found", "job not found or expired");
    std::lock_guard<std::mutex> lock(job->mu);
    return make_api_json(200, job_json(*job));
  }

  return api_error(404, "not_found", "unknown endpoint");
}

}  // namespace frt::web
