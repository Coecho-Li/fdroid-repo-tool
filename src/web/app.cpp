#include "app.hpp"

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

#include "apk.hpp"
#include "checks.hpp"
#include "config.hpp"
#include "diff.hpp"
#include "exec.hpp"
#include "i18n.hpp"
#include "json.hpp"
#include "publish.hpp"
#include "release.hpp"
#include "repo_state.hpp"
#include "scan.hpp"
#include "stage.hpp"
#include "web/http.hpp"
#include "web/pages.hpp"
#include "yaml.hpp"

namespace frt::web {
namespace {

std::string trim(std::string s) {
  auto not_space = [](unsigned char c) { return !std::isspace(c); };
  s.erase(s.begin(), std::find_if(s.begin(), s.end(), not_space));
  s.erase(std::find_if(s.rbegin(), s.rend(), not_space).base(), s.end());
  return s;
}

std::string join_categories(const std::vector<std::string>& cats) {
  std::string out;
  for (std::size_t i = 0; i < cats.size(); ++i) {
    if (i) out += ", ";
    out += cats[i];
  }
  return out;
}

std::vector<std::string> split_categories(const std::string& text) {
  std::vector<std::string> out;
  std::string current;
  for (char c : text) {
    if (c == ',' || c == '\n') {
      std::string value = trim(current);
      if (!value.empty()) out.push_back(value);
      current.clear();
    } else {
      current.push_back(c);
    }
  }
  std::string value = trim(current);
  if (!value.empty()) out.push_back(value);
  return out;
}

std::string normalize_newlines(std::string s) {
  std::string out;
  out.reserve(s.size());
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '\r') {
      if (i + 1 < s.size() && s[i + 1] == '\n') continue;
      out.push_back('\n');
    } else {
      out.push_back(s[i]);
    }
  }
  return out;
}

FormFields fields_from(const MetadataInfo& meta) {
  FormFields f;
  f.name = meta.get("Name");
  f.summary = meta.get("Summary");
  f.description = meta.get("Description");
  f.license = meta.get("License");
  auto cats = meta.lists.find("Categories");
  if (cats != meta.lists.end()) f.categories = join_categories(cats->second);
  f.source_code = meta.get("SourceCode");
  f.issue_tracker = meta.get("IssueTracker");
  f.website = meta.get("WebSite");
  f.author_name = meta.get("AuthorName");
  return f;
}

FormFields fields_from(const Request& req) {
  FormFields f;
  f.name = trim(req.param("name"));
  f.summary = trim(req.param("summary"));
  f.description = normalize_newlines(req.param("description"));
  f.license = trim(req.param("license"));
  f.categories = req.param("categories");
  f.source_code = trim(req.param("source_code"));
  f.issue_tracker = trim(req.param("issue_tracker"));
  f.website = trim(req.param("website"));
  f.author_name = trim(req.param("author_name"));
  return f;
}

MetadataEdit edit_from(const FormFields& f, long long version_code,
                       const std::string& version_name) {
  MetadataEdit e;
  e.name = f.name;
  e.summary = f.summary;
  e.description = f.description;
  e.license = f.license;
  e.categories = split_categories(f.categories);
  e.source_code = f.source_code;
  e.issue_tracker = f.issue_tracker;
  e.website = f.website;
  e.author_name = f.author_name;
  e.version_code = version_code;
  e.version_name = version_name;
  return e;
}

std::string notice_text(const std::string& code) {
  if (code == "saved") return tr("web.saved");
  if (code == "uploaded") return tr("web.uploaded");
  if (code == "settings_saved") return tr("web.settings_saved");
  if (code == "repo_initialized") return tr("web.repo_initialized");
  if (code == "key_created") return tr("web.key_created");
  return {};
}

std::string error_text(const std::string& code) {
  if (code == "no_selection") return tr("web.err_no_selection");
  if (code == "blocked") return tr("web.blocked_hint");
  if (code == "ack_required") return tr("web.preview.need_ack");
  if (code == "confirmation_required") return tr("web.preview.need_typed");
  if (code == "preview_expired") return tr("web.preview_expired");
  if (code == "publish_in_progress") return tr("web.busy_body");
  if (code == "no_files") return tr("web.upload_no_files");
  if (code == "upload_too_many") return tr("web.upload_too_many");
  if (code == "upload_not_ready") return tr("web.upload_not_ready");
  if (code == "upload_failed") return tr("web.upload_failed");
  if (code == "confirm_required") return tr("web.settings_confirm_required");
  if (code == "key_failed") return tr("web.key_failed");
  if (code == "invalid_config") return tr("web.settings_invalid");
  return {};
}

std::string iso_utc_time(long long t) {
  if (t <= 0) return {};
  std::time_t tt = static_cast<std::time_t>(t);
  std::tm tm{};
  gmtime_r(&tt, &tm);
  char buf[32];
  std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S UTC", &tm);
  return buf;
}

std::string apk_key(const ApkInfo& a) {
  return a.package + ":" + std::to_string(a.version_code);
}

std::string normalize_language_tag(std::string tag) {
  tag = trim(tag);
  std::transform(tag.begin(), tag.end(), tag.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  if (tag == "zh" || tag.rfind("zh-", 0) == 0 || tag.rfind("zh_", 0) == 0) return "zh-CN";
  if (tag == "en" || tag.rfind("en-", 0) == 0 || tag.rfind("en_", 0) == 0) return "en-US";
  return {};
}

std::string cookie_value(const std::string& header, const std::string& key) {
  std::size_t start = 0;
  while (start <= header.size()) {
    std::size_t semi = header.find(';', start);
    std::string part = header.substr(start, semi == std::string::npos ? std::string::npos
                                                                      : semi - start);
    auto eq = part.find('=');
    if (eq != std::string::npos && trim(part.substr(0, eq)) == key) {
      return trim(part.substr(eq + 1));
    }
    if (semi == std::string::npos) break;
    start = semi + 1;
  }
  return {};
}

// Pick the best supported language from an Accept-Language header using the
// q-values.  Ties keep the order sent by the requester.
std::string accept_language(const std::string& header) {
  std::string best;
  double best_q = -1.0;
  int order = 0;
  std::size_t start = 0;
  while (start <= header.size()) {
    std::size_t comma = header.find(',', start);
    std::string item = header.substr(start, comma == std::string::npos ? std::string::npos
                                                                       : comma - start);
    double q = 1.0;
    auto semi = item.find(';');
    std::string tag = item;
    if (semi != std::string::npos) {
      tag = item.substr(0, semi);
      std::string rest = item.substr(semi + 1);
      auto qpos = rest.find("q=");
      if (qpos != std::string::npos) {
        char* end = nullptr;
        double parsed = std::strtod(rest.c_str() + qpos + 2, &end);
        if (end != rest.c_str() + qpos + 2) q = parsed;
      }
    }
    std::string normalized = normalize_language_tag(tag);
    if (!normalized.empty() && q > 0.0 &&
        (q > best_q || (q == best_q && best.empty()))) {
      best = normalized;
      best_q = q;
    }
    (void)order++;
    if (comma == std::string::npos) break;
    start = comma + 1;
  }
  return best;
}

// Daemon/web processes must not depend on the server's locale: the language
// for each request comes from ?lang=, an explicit UI cookie, the browser
// Accept-Language header, and finally the server's configured fallback.
void apply_request_language(const std::string& configured_default, const Request& req) {
  std::string chosen = normalize_language_tag(req.param("lang"));
  if (chosen.empty()) {
    auto cookie = req.headers.find("cookie");
    if (cookie != req.headers.end()) {
      chosen = normalize_language_tag(cookie_value(cookie->second, "frt_lang"));
    }
  }
  if (chosen.empty()) {
    auto accept = req.headers.find("accept-language");
    if (accept != req.headers.end()) chosen = accept_language(accept->second);
  }
  if (chosen.empty()) {
    std::string fallback = normalize_language_tag(configured_default);
    chosen = fallback.empty() ? std::string("en-US") : fallback;
  }
  set_language_setting(chosen);
}

PreviewView make_preview_view(const Repo& repo, const Preview& pv) {
  PreviewView view;
  view.id = pv.appid;
  if (view.id.empty() && !pv.ri.apks.empty()) view.id = pv.ri.apks.front().package;
  view.preview_id = pv.id;
  view.upload_id = pv.upload_id;
  if (!pv.upload_id.empty()) {
    view.back_url = "/upload/" + url_encode(pv.upload_id);
    view.back_label = tr("web.back_to_upload");
  } else {
    view.back_url = "/sources";
    view.back_label = tr("web.back_to_sources");
  }
  for (const auto& a : pv.ri.apks) {
    PreviewApk pa;
    pa.appid = a.package;
    pa.version_name = a.version_name;
    pa.apk_path = a.path.string();
    pa.size = human_size(a.size);
    pa.version_code = a.version_code;
    view.apks.push_back(std::move(pa));
  }
  FoldPolicy fp;
  fp.show_unchanged = true;
  fp.unchanged_fold = 8;
  fp.detail = "normal";
  std::ostringstream diff;
  for (const auto& line : render_diff_text(pv.ri.diff, fp)) diff << line << "\n";
  view.diff = diff.str();
  view.issues = pv.ri.issues;
  view.preflight = pv.ri.preflight;
  view.blocks = count_issues(pv.ri.issues, Severity::Block) +
                count_issues(pv.ri.preflight, Severity::Block);
  view.warns = count_issues(pv.ri.issues, Severity::Warn) +
               count_issues(pv.ri.preflight, Severity::Warn);
  view.oks = count_issues(pv.ri.issues, Severity::Ok) +
             count_issues(pv.ri.preflight, Severity::Ok);
  view.blocked = pv.blocked;
  view.needs_ack = pv.needs_ack;
  view.replace = pv.replace;
  view.allow_replace = pv.allow_replace;
  view.confirm_text = pv.confirm_text;
  view.warnings = pv.warnings;
  for (const auto& cp : pv.plan.copies) {
    view.plan.push_back("cp  " + cp.src.string() + " -> " + cp.dst.string());
  }
  if (pv.plan.signs_unsigned) {
    view.plan.push_back("! " + trf("publish.signs_unsigned", pv.plan.unsigned_count));
  }
  for (const auto& id : pv.plan.create_metadata) {
    view.plan.push_back(trf("publish.meta_plan", id, metadata_path(repo, id).string()));
  }
  for (const auto& op : pv.plan.icons) {
    view.plan.push_back(
        trf("publish.icon_plan", op.appid, op.src.filename().string(), op.dst.string()));
  }
  for (const auto& p : pv.plan.removals) {
    view.plan.push_back("rm  " + p.string() + " (duplicate)");
  }
  for (const auto& c : pv.plan.commands) {
    view.plan.push_back("$   " + (c.display.empty() ? display_argv(c.argv) : c.display));
  }
  if (pv.plan.needs_replace) view.plan.push_back("! " + tr("publish.confirm_replace"));
  if (!pv.plan.ok) view.plan.push_back(pv.plan.error);
  return view;
}

std::string make_serial_id(const char* prefix, unsigned long long seq) {
  std::ostringstream os;
  os << prefix << std::hex << static_cast<unsigned long long>(std::time(nullptr)) << "-"
     << (seq & 0xffff) << std::dec << "-" << seq;
  return os.str();
}

}  // namespace

Controller::Controller(WebOptions opts, ConfigLoad cl, Repo repo)
    : opts_(std::move(opts)), cl_(std::move(cl)), repo_(std::move(repo)) {
  artifacts_ = opts_.artifacts.empty() ? cl_.cfg.artifacts : opts_.artifacts;
}

void Controller::scan() {
  if (artifacts_.empty()) return;
  std::vector<ApkInfo> apks = scan_apks(artifacts_, cl_.cfg.scan_depth, true);
  std::vector<AppSet> sets = group_apks(apks);
  std::lock_guard<std::mutex> lock(snap_mu_);
  apks_ = std::move(apks);
  sets_ = std::move(sets);
}

Snapshot Controller::snapshot() const {
  std::lock_guard<std::mutex> lock(snap_mu_);
  return Snapshot{apks_, sets_};
}

const AppSet* Controller::find_set(const Snapshot& snap, const std::string& appid) const {
  for (const auto& s : snap.sets) {
    if (s.appid == appid) return &s;
  }
  return nullptr;
}

std::vector<std::size_t> Controller::apks_for(const Snapshot& snap,
                                              const std::string& appid) const {
  std::vector<std::size_t> out;
  const AppSet* set = find_set(snap, appid);
  if (set == nullptr) return out;
  out = set->apks;
  std::sort(out.begin(), out.end(), [&](std::size_t a, std::size_t b) {
    return snap.apks[a].version_code > snap.apks[b].version_code;
  });
  return out;
}

const ApkInfo* Controller::newest_apk(const Snapshot& snap, const std::string& appid) const {
  auto idx = apks_for(snap, appid);
  if (idx.empty()) return nullptr;
  return &snap.apks[idx.front()];
}

std::string Controller::next_job_id() {
  unsigned long long seq = ++job_seq_;
  std::ostringstream os;
  os << "j" << std::hex << seq;
  return os.str();
}

std::string Controller::next_upload_id() {
  return make_serial_id("u", ++upload_seq_);
}

std::string Controller::next_preview_id() {
  return make_serial_id("p", ++preview_seq_);
}

bool Controller::publish_running_locked() const {
  for (const auto& [id, job] : jobs_) {
    (void)id;
    if (!job) continue;
    std::lock_guard<std::mutex> jl(job->mu);
    if (job->running && job->kind == "publish") return true;
  }
  return false;
}

std::shared_ptr<Job> Controller::create_job(const std::string& kind, const std::string& appid,
                                            const std::string& upload_id,
                                            const std::string& result_url,
                                            bool exclusive_publish, std::string* error_code,
                                            std::string* error_message) {
  std::lock_guard<std::mutex> lock(jobs_mu_);
  if (exclusive_publish && publish_running_locked()) {
    if (error_code) *error_code = "publish_in_progress";
    if (error_message) *error_message = "another publish job is already running";
    return nullptr;
  }
  auto job = std::make_shared<Job>();
  job->id = next_job_id();
  job->kind = kind;
  job->appid = appid;
  job->upload_id = upload_id;
  job->result_url = result_url;
  job->created = static_cast<long long>(std::time(nullptr));
  job->running = true;
  jobs_[job->id] = job;
  if (jobs_.size() > 100) {
    for (auto it = jobs_.begin(); it != jobs_.end() && jobs_.size() > 60;) {
      bool done = false;
      {
        std::lock_guard<std::mutex> jl(it->second->mu);
        done = !it->second->running;
      }
      if (done && it->first != job->id) {
        it = jobs_.erase(it);
      } else {
        ++it;
      }
    }
  }
  return job;
}

std::shared_ptr<Job> Controller::find_job(const std::string& id) const {
  std::lock_guard<std::mutex> lock(jobs_mu_);
  auto it = jobs_.find(id);
  return it == jobs_.end() ? nullptr : it->second;
}

fs::path Controller::upload_root() const {
  return default_cache_root() / "web-uploads";
}

std::uint64_t Controller::max_upload_bytes() const {
  int mb = cl_.cfg.web.max_upload_mb > 0 ? cl_.cfg.web.max_upload_mb : 256;
  return static_cast<std::uint64_t>(mb) * 1024ull * 1024ull;
}

Response Controller::handle(const Request& req) {
  try {
    std::string fallback;
    {
      std::lock_guard<std::mutex> lock(config_mu_);
      fallback = cl_.cfg.ui.language;
    }
    apply_request_language(fallback, req);
    if (req.is_api()) return handle_api(req);
    return handle_html(req);
  } catch (const std::exception& e) {
    if (req.is_api()) {
      Json err = Json::make_object();
      err["code"] = Json::make_string("internal_error");
      err["message"] = Json::make_string(e.what());
      Json root = Json::make_object();
      root["error"] = std::move(err);
      return Response::json(std::move(root), 500);
    }
    return Response::text(std::string("internal error: ") + e.what() + "\n", 500);
  }
}

void Controller::wait_for_jobs() {
  for (;;) {
    bool running = false;
    {
      std::lock_guard<std::mutex> lock(jobs_mu_);
      for (const auto& [id, job] : jobs_) {
        (void)id;
        std::lock_guard<std::mutex> jl(job->mu);
        if (job->running) running = true;
      }
    }
    if (!running) return;
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
}

Response Controller::handle_html(const Request& req) {
  if (req.parse_status != 0) {
    return Response::html(
        page_message(tr("web.bad_request"),
                     req.parse_error.empty() ? tr("web.bad_request") : req.parse_error),
        req.parse_status);
  }
  const std::string& path = req.path;
  if (path == "/") {
    if (req.method != "GET") return Response::text("method not allowed\n", 405);
    if (req.param("rescan") == "1") scan();
    return Response::html(page_home(home_view(req.param("notice"))));
  }
  if (path == "/sources") {
    if (req.method != "GET") return Response::text("method not allowed\n", 405);
    return sources_view(req.param("error"));
  }
  if (path == "/new") {
    if (req.method == "GET") return new_view(req.param("appid"), {});
    if (req.method == "POST") return save_new(req);
    return Response::text("method not allowed\n", 405);
  }
  if (path == "/preview") {
    if (req.method == "POST") return create_preview(req);
    if (req.method == "GET") {
      std::string appid = req.param("appid");
      if (!appid.empty()) return preview_for_app(appid);
      return Response::redirect("/sources");
    }
    return Response::text("method not allowed\n", 405);
  }
  if (path == "/publish") {
    if (req.method != "POST") return Response::text("method not allowed\n", 405);
    return publish(req);
  }
  if (path == "/upload") {
    if (req.method == "GET") return uploads_view(req.param("notice"), req.param("error"));
    if (req.method == "POST") return upload_create(req);
    return Response::text("method not allowed\n", 405);
  }
  if (path == "/checks") {
    if (req.method != "GET") return Response::text("method not allowed\n", 405);
    return checks_view(false);
  }
  if (path == "/preflight") {
    if (req.method != "GET") return Response::text("method not allowed\n", 405);
    return checks_view(true);
  }
  if (path == "/verify") {
    if (req.method != "GET") return Response::text("method not allowed\n", 405);
    return verify_view();
  }
  if (path == "/repo") {
    if (req.method != "GET") return Response::text("method not allowed\n", 405);
    return repo_view();
  }
  if (path == "/jobs") {
    if (req.method != "GET") return Response::text("method not allowed\n", 405);
    return jobs_view();
  }
  if (path == "/settings") {
    if (req.method == "GET") {
      return settings_view(req.param("notice"), req.param("error"), {});
    }
    if (req.method == "POST") return settings_save(req);
    return Response::text("method not allowed\n", 405);
  }
  static const std::string settings_prefix = "/settings/";
  if (path.rfind(settings_prefix, 0) == 0) {
    if (req.method != "POST") return Response::text("method not allowed\n", 405);
    return settings_action(path.substr(settings_prefix.size()), req);
  }
  static const std::string lang_prefix = "/language/";
  if (path.rfind(lang_prefix, 0) == 0) {
    if (req.method != "GET") return Response::text("method not allowed\n", 405);
    return language_switch(path.substr(lang_prefix.size()), req);
  }
  static const std::string upload_prefix = "/upload/";
  if (path.rfind(upload_prefix, 0) == 0) {
    if (req.method != "GET") return Response::text("method not allowed\n", 405);
    return upload_view(path.substr(upload_prefix.size()), req.param("notice"),
                       req.param("error"));
  }
  static const std::string app_prefix = "/app/";
  if (path.rfind(app_prefix, 0) == 0) {
    std::string id = path.substr(app_prefix.size());
    if (req.method == "GET") return app_view(id, req.param("notice"), {});
    if (req.method == "POST") return save_app(req, id);
    return Response::text("method not allowed\n", 405);
  }
  static const std::string preview_id_prefix = "/preview/id/";
  if (path.rfind(preview_id_prefix, 0) == 0) {
    if (req.method != "GET") return Response::text("method not allowed\n", 405);
    return preview_view(path.substr(preview_id_prefix.size()), req.param("notice"),
                        req.param("error"));
  }
  static const std::string preview_prefix = "/preview/";
  if (path.rfind(preview_prefix, 0) == 0) {
    if (req.method != "GET") return Response::text("method not allowed\n", 405);
    return preview_for_app(path.substr(preview_prefix.size()));
  }
  static const std::string job_prefix = "/job/";
  if (path.rfind(job_prefix, 0) == 0) {
    if (req.method != "GET") return Response::text("method not allowed\n", 405);
    return job_view(path.substr(job_prefix.size()));
  }
  return Response::html(page_message(tr("web.not_found_title"), tr("web.not_found_body")), 404);
}

HomeView Controller::home_view(const std::string& notice_code) {
  Snapshot snap = snapshot();
  RepoState state = load_repo_state(repo_);
  HomeView view;
  view.repo_name = repo_.name;
  view.artifacts = artifacts_.string();
  view.notice = notice_text(notice_code);

  std::vector<std::string> ids;
  for (const auto& s : snap.sets) ids.push_back(s.appid);
  auto meta = load_metadata_for(repo_, ids);

  for (const auto& s : snap.sets) {
    auto it = meta.find(s.appid);
    const MetadataInfo* m = it == meta.end() ? nullptr : &it->second;
    const ApkInfo* apk = newest_apk(snap, s.appid);
    AppRow row;
    row.appid = s.appid;
    row.version_name = s.newest_version_name;
    row.version_code = s.newest_version_code;
    row.status = tr(set_status_key(compare_with_repo(s, snap.apks, state)));
    row.has_metadata = m != nullptr && m->exists;
    row.apk_ok = apk != nullptr && apk->ok();
    if (apk != nullptr) {
      row.apk_path = apk->path.string();
      row.apk_size = human_size(apk->size);
      if (!apk->label.empty()) row.name = apk->label;
    }
    if (m != nullptr && !m->display_name().empty()) row.name = m->display_name();
    view.apps.push_back(std::move(row));
  }

  for (const auto& [id, app] : state.apps) {
    PublishedRow row;
    row.appid = id;
    row.versions = app.versions.size();
    std::string vname;
    for (const auto& [vc, v] : app.versions) {
      if (vc >= row.latest_version_code) {
        row.latest_version_code = vc;
        vname = v.version_name;
        row.signer = short_fingerprint(v.signer);
      }
    }
    (void)vname;
    auto it = meta.find(id);
    if (it != meta.end()) row.name = it->second.display_name();
    view.published.push_back(std::move(row));
  }
  std::sort(view.published.begin(), view.published.end(),
            [](const PublishedRow& a, const PublishedRow& b) { return a.appid < b.appid; });
  return view;
}

Response Controller::new_view(const std::string& appid, const std::vector<std::string>& errors) {
  Snapshot snap = snapshot();
  if (appid.empty()) {
    NewView view;
    view.chooser = true;
    view.errors = errors;
    for (const auto& s : snap.sets) {
      auto meta = load_metadata(repo_, s.appid);
      const ApkInfo* apk = newest_apk(snap, s.appid);
      AppRow row;
      row.appid = s.appid;
      row.version_name = s.newest_version_name;
      row.version_code = s.newest_version_code;
      row.has_metadata = meta.exists;
      row.apk_ok = apk != nullptr && apk->ok();
      if (apk != nullptr) {
        row.apk_size = human_size(apk->size);
        row.name = apk->label;
      }
      view.choices.push_back(std::move(row));
    }
    return Response::html(page_new(view));
  }

  if (!is_valid_appid(appid)) {
    return Response::html(page_message(tr("web.bad_request"), tr("web.bad_appid")), 400);
  }
  const AppSet* set = find_set(snap, appid);
  if (set == nullptr) {
    return new_view("", {trf("web.app_not_found", appid)});
  }
  MetadataInfo meta = load_metadata(repo_, appid);
  if (meta.exists) {
    return Response::redirect("/app/" + url_encode(appid));
  }
  const ApkInfo* apk = newest_apk(snap, appid);
  NewView view;
  view.errors = errors;
  view.appid = appid;
  view.version_name = set->newest_version_name;
  view.version_code = set->newest_version_code;
  if (apk != nullptr) {
    view.apk_path = apk->path.string();
    view.fields.name = apk->label;
  }
  if (view.fields.name.empty()) view.fields.name = appid;
  view.fields.categories = "Uncategorized";
  return Response::html(page_new(view));
}

Response Controller::save_new(const Request& req) {
  std::string appid = trim(req.param("appid"));
  if (!is_valid_appid(appid)) {
    return Response::html(page_message(tr("web.bad_request"), tr("web.bad_appid")), 400);
  }
  Snapshot snap = snapshot();
  const AppSet* set = find_set(snap, appid);
  if (set == nullptr) {
    return new_view("", {trf("web.app_not_found", appid)});
  }
  MetadataInfo existing = load_metadata(repo_, appid);
  if (existing.exists) return Response::redirect("/app/" + url_encode(appid));

  FormFields fields = fields_from(req);
  std::string err;
  bool ok = false;
  {
    std::lock_guard<std::mutex> lock(metadata_mu_);
    ok = save_metadata(repo_, appid,
                       edit_from(fields, set->newest_version_code, set->newest_version_name),
                       &err);
  }
  if (!ok) {
    return new_view(appid, {trf("web.save_failed", err)});
  }
  return Response::redirect("/preview/" + url_encode(appid) + "?notice=saved");
}

Response Controller::app_view(const std::string& appid, const std::string& notice_code,
                              const std::vector<std::string>& errors) {
  if (!is_valid_appid(appid)) {
    return Response::html(page_message(tr("web.bad_request"), tr("web.bad_appid")), 400);
  }
  MetadataInfo meta = load_metadata(repo_, appid);
  if (!meta.exists) {
    return Response::redirect("/new?appid=" + url_encode(appid));
  }
  Snapshot snap = snapshot();
  RepoState state = load_repo_state(repo_);
  AppView view;
  view.appid = appid;
  view.notice = notice_text(notice_code);
  view.errors = errors;
  view.fields = fields_from(meta);

  auto state_it = state.apps.find(appid);
  for (std::size_t idx : apks_for(snap, appid)) {
    const ApkInfo& apk = snap.apks[idx];
    VersionRow row;
    row.version_code = apk.version_code;
    row.version_name = apk.version_name;
    row.size = human_size(apk.size);
    row.signer = apk.signature_ok ? short_fingerprint(apk.signer) : tr("sources.no_signer");
    row.apk_path = apk.path.string();
    if (state_it != state.apps.end() &&
        state_it->second.versions.count(apk.version_code) != 0) {
      row.published = true;
    }
    view.versions.push_back(std::move(row));
  }
  if (state_it != state.apps.end()) {
    for (const auto& [vc, v] : state_it->second.versions) {
      VersionRow row;
      row.version_code = vc;
      row.version_name = v.version_name;
      row.size = human_size(v.size);
      row.signer = short_fingerprint(v.signer);
      row.published = true;
      view.published_versions.push_back(std::move(row));
    }
    std::sort(view.published_versions.begin(), view.published_versions.end(),
              [](const VersionRow& a, const VersionRow& b) {
                return a.version_code > b.version_code;
              });
  }
  return Response::html(page_app(view));
}

Response Controller::save_app(const Request& req, const std::string& appid) {
  if (!is_valid_appid(appid)) {
    return Response::html(page_message(tr("web.bad_request"), tr("web.bad_appid")), 400);
  }
  MetadataInfo meta = load_metadata(repo_, appid);
  if (!meta.exists) {
    return Response::redirect("/new?appid=" + url_encode(appid));
  }
  FormFields fields = fields_from(req);
  std::string err;
  bool ok = false;
  {
    std::lock_guard<std::mutex> lock(metadata_mu_);
    ok = save_metadata(repo_, appid, edit_from(fields, 0, {}), &err);
  }
  if (!ok) {
    return app_view(appid, "", {trf("web.save_failed", err)});
  }
  return Response::redirect("/app/" + url_encode(appid) + "?notice=saved");
}

Response Controller::sources_view(const std::string& error_code) {
  Snapshot snap = snapshot();
  RepoState state = load_repo_state(repo_);
  std::vector<std::string> ids;
  for (const auto& s : snap.sets) ids.push_back(s.appid);
  auto meta = load_metadata_for(repo_, ids);
  SourcesView view;
  view.artifacts = artifacts_.string();
  view.error = error_text(error_code);
  for (const auto& s : snap.sets) {
    const SetStatus status = compare_with_repo(s, snap.apks, state);
    auto mit = meta.find(s.appid);
    const MetadataInfo* m = mit == meta.end() ? nullptr : &mit->second;
    for (std::size_t idx : apks_for(snap, s.appid)) {
      const ApkInfo& a = snap.apks[idx];
      SourceRow row;
      row.appid = a.package;
      row.name = m != nullptr ? m->display_name() : std::string{};
      if (row.name.empty()) row.name = a.label;
      row.key = apk_key(a);
      row.version_code = a.version_code;
      row.version_name = a.version_name;
      row.size = human_size(a.size);
      row.signer = a.signature_ok ? short_fingerprint(a.signer) : tr("sources.no_signer");
      row.status = tr(set_status_key(status));
      row.has_metadata = m != nullptr && m->exists;
      row.apk_ok = a.ok();
      row.error = a.error;
      view.rows.push_back(std::move(row));
    }
  }
  return Response::html(page_sources(view));
}

Response Controller::create_preview(const Request& req) {
  std::vector<std::string> tokens = req.params("sel");
  std::string upload_id = trim(req.param("upload_id"));
  std::vector<ApkInfo> selected;
  std::string back = upload_id.empty() ? "/sources" : "/upload/" + url_encode(upload_id);

  if (!upload_id.empty()) {
    auto up = find_upload(upload_id);
    if (!up) {
      return Response::html(page_message(tr("web.not_found_title"), tr("web.upload_not_found")),
                            404);
    }
    std::set<std::string> want;
    for (const auto& t : tokens) want.insert(t);
    std::lock_guard<std::mutex> lock(up->mu);
    if (up->status != "ready" && up->status != "published") {
      return Response::redirect("/upload/" + url_encode(upload_id) + "?error=upload_not_ready");
    }
    for (const auto& a : up->apks) {
      if (want.count(apk_key(a)) != 0) selected.push_back(a);
    }
  } else {
    Snapshot snap = snapshot();
    std::map<std::string, std::size_t> index;
    for (std::size_t i = 0; i < snap.apks.size(); ++i) index[apk_key(snap.apks[i])] = i;
    std::set<std::string> seen;
    for (const auto& t : tokens) {
      if (!seen.insert(t).second) continue;
      auto it = index.find(t);
      if (it != index.end()) selected.push_back(snap.apks[it->second]);
    }
  }
  if (selected.empty()) {
    return Response::redirect(back + "?error=no_selection");
  }
  std::string hint;
  if (upload_id.empty() && selected.size() == 1) hint = selected.front().package;
  std::string err;
  auto pv = make_preview(selected, upload_id, hint, &err);
  if (!pv) {
    return Response::html(page_message(tr("ui.error"), err), 409);
  }
  return Response::redirect("/preview/id/" + url_encode(pv->id));
}

Response Controller::preview_view(const std::string& preview_id,
                                  const std::string& notice_code,
                                  const std::string& error_code) {
  auto pv = find_preview(preview_id);
  if (!pv) {
    return Response::html(
        page_message(tr("web.preview_title"), tr("web.preview_expired")), 404);
  }
  PreviewView view = make_preview_view(repo_, *pv);
  view.notice = notice_text(notice_code);
  view.error = error_text(error_code);
  return Response::html(page_preview(view));
}

Response Controller::preview_for_app(const std::string& appid) {
  if (!is_valid_appid(appid)) {
    return Response::html(page_message(tr("web.bad_request"), tr("web.bad_appid")), 400);
  }
  MetadataInfo meta = load_metadata(repo_, appid);
  if (!meta.exists) {
    return Response::redirect("/new?appid=" + url_encode(appid));
  }
  Snapshot snap = snapshot();
  const ApkInfo* apk = newest_apk(snap, appid);
  if (apk == nullptr) {
    return Response::html(
        page_message(tr("web.no_apks_title"), trf("web.no_apks_for_app", appid)), 404);
  }
  if (!apk->ok()) {
    return Response::html(
        page_message(tr("web.no_apks_title"),
                     trf("web.apk_error", apk->path.string(), apk->error)),
        400);
  }
  std::string err;
  auto pv = make_preview(std::vector<ApkInfo>{*apk}, "", appid, &err);
  if (!pv) {
    return Response::html(page_message(tr("ui.error"), err), 409);
  }
  return Response::redirect("/preview/id/" + url_encode(pv->id));
}

Response Controller::publish(const Request& req) {
  const std::string preview_id = trim(req.param("preview_id"));
  const bool ack = req.param("ack") == "1";
  const std::string typed = trim(req.param("typed"));
  if (preview_id.empty()) {
    return Response::redirect("/sources?error=preview_expired");
  }

  std::shared_ptr<Preview> pv;
  std::shared_ptr<Job> job;
  {
    std::lock_guard<std::mutex> lock(previews_mu_);
    const long long now = static_cast<long long>(std::time(nullptr));
    auto it = previews_.find(preview_id);
    if (it == previews_.end() || !it->second || now - it->second->created > 3600) {
      if (it != previews_.end()) previews_.erase(it);
      return Response::redirect("/sources?error=preview_expired");
    }
    pv = it->second;
    const std::string back = "/preview/id/" + url_encode(preview_id);
    if (pv->blocked) return Response::redirect(back + "?error=blocked");
    if (pv->needs_ack && !ack) return Response::redirect(back + "?error=ack_required");
    if (pv->replace && typed != repo_.name) {
      return Response::redirect(back + "?error=confirmation_required");
    }
    std::string code, msg;
    job = create_job("publish", pv->appid, pv->upload_id,
                     pv->upload_id.empty() ? std::string{}
                                           : "/upload/" + url_encode(pv->upload_id),
                     true, &code, &msg);
    if (!job) return Response::redirect(back + "?error=publish_in_progress");
    previews_.erase(it);
  }

  Repo repo = repo_;
  Config cfg = cl_.cfg;
  FdroidConfig conf = pv->ri.conf;
  RepoState state = pv->ri.state;
  auto metadata = pv->ri.metadata;
  auto apks = pv->ri.apks;
  std::shared_ptr<Upload> up;
  if (!pv->upload_id.empty()) up = find_upload(pv->upload_id);
  const std::string job_lang = language_code();
  std::thread([job, repo, cfg, conf, state, metadata, apks, up, job_lang]() mutable {
    set_language_setting(job_lang);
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

  return Response::redirect("/job/" + url_encode(job->id));
}

Response Controller::job_view(const std::string& id) {
  auto job = find_job(id);
  if (!job) {
    return Response::html(page_message(tr("web.not_found_title"), tr("web.job_unknown")), 404);
  }
  JobView view;
  view.id = id;
  {
    std::lock_guard<std::mutex> lock(job->mu);
    view.kind = job->kind;
    view.appid = job->appid;
    view.upload_id = job->upload_id;
    view.running = job->running;
    view.ok = job->ok;
    view.rolled_back = job->rolled_back;
    view.error = job->error;
    view.log = job->log;
    view.verify = job->verify;
    view.created = job->created;
  }
  return Response::html(page_job(view));
}

Response Controller::jobs_view() {
  JobsView view;
  std::vector<std::shared_ptr<Job>> list;
  {
    std::lock_guard<std::mutex> lock(jobs_mu_);
    for (const auto& [id, j] : jobs_) {
      (void)id;
      if (j) list.push_back(j);
    }
  }
  for (const auto& j : list) {
    JobRow row;
    bool running = true;
    bool ok = false;
    {
      std::lock_guard<std::mutex> lock(j->mu);
      row.id = j->id;
      row.kind = j->kind;
      row.appid = j->appid;
      row.upload_id = j->upload_id;
      row.created = j->created;
      running = j->running;
      ok = j->ok;
    }
    row.state = running ? tr("web.job_state_running")
                        : (ok ? tr("web.job_state_done") : tr("web.job_state_failed"));
    view.jobs.push_back(std::move(row));
  }
  std::sort(view.jobs.begin(), view.jobs.end(), [](const JobRow& a, const JobRow& b) {
    if (a.created != b.created) return a.created > b.created;
    return a.id > b.id;
  });
  return Response::html(page_jobs(view));
}

Response Controller::uploads_view(const std::string& notice_code,
                                  const std::string& error_code) {
  UploadsView view;
  view.notice = notice_text(notice_code);
  view.error = error_text(error_code);
  view.max_upload_mb = cl_.cfg.web.max_upload_mb;
  view.max_upload_files = cl_.cfg.web.max_upload_files;
  std::vector<std::shared_ptr<Upload>> list;
  {
    std::lock_guard<std::mutex> lock(uploads_mu_);
    for (const auto& [id, up] : uploads_) {
      (void)id;
      if (up) list.push_back(up);
    }
  }
  for (const auto& up : list) {
    UploadRow row;
    {
      std::lock_guard<std::mutex> lock(up->mu);
      row.id = up->id;
      row.created = iso_utc_time(up->created);
      row.status = up->status;
      row.error = up->error;
      row.bytes = up->bytes;
      row.files = up->files.size();
      row.apks = up->apks.size();
    }
    view.uploads.push_back(std::move(row));
  }
  std::sort(view.uploads.begin(), view.uploads.end(),
            [](const UploadRow& a, const UploadRow& b) { return a.id > b.id; });
  return Response::html(page_uploads(view));
}

Response Controller::upload_create(const Request& req) {
  std::vector<const UploadedFile*> files;
  for (const auto& f : req.files) {
    if (f.field == "files") files.push_back(&f);
  }
  if (files.empty()) return Response::redirect("/upload?error=no_files");
  std::string err;
  auto up = store_upload(files, &err);
  if (!up) {
    const std::string code =
        err.find("too many") != std::string::npos ? "upload_too_many" : "upload_failed";
    return Response::redirect("/upload?error=" + code);
  }
  auto job = start_upload_scan(up, "/upload/" + url_encode(up->id));
  if (!job) {
    return Response::html(page_message(tr("ui.error"), tr("web.job_failed")), 500);
  }
  return Response::redirect("/upload/" + url_encode(up->id));
}

Response Controller::upload_view(const std::string& id, const std::string& notice_code,
                                 const std::string& error_code) {
  auto up = find_upload(id);
  if (!up) {
    return Response::html(page_message(tr("web.not_found_title"), tr("web.upload_not_found")),
                          404);
  }
  UploadDetailView view;
  view.id = id;
  view.notice = notice_text(notice_code);
  view.error = error_text(error_code);
  std::vector<ApkInfo> apks;
  {
    std::lock_guard<std::mutex> lock(up->mu);
    view.status = up->status;
    view.error = up->error.empty() ? view.error : up->error;
    view.bytes = up->bytes;
    for (const auto& f : up->files) {
      UploadFileRow row;
      row.name = f.name;
      row.size = human_size(f.size);
      row.appid = f.appid;
      row.version_code = f.version_code;
      row.version_name = f.version_name;
      row.error = f.error;
      view.files.push_back(std::move(row));
    }
    apks = up->apks;
  }
  std::vector<std::string> ids;
  for (const auto& a : apks) ids.push_back(a.package);
  auto meta = load_metadata_for(repo_, ids);
  for (const auto& a : apks) {
    UploadApkRow row;
    row.key = apk_key(a);
    row.appid = a.package;
    row.name = a.label;
    row.version_code = a.version_code;
    row.version_name = a.version_name;
    row.size = human_size(a.size);
    row.signer = a.signature_ok ? short_fingerprint(a.signer) : tr("sources.no_signer");
    auto it = meta.find(a.package);
    const bool has_meta = it != meta.end() && it->second.exists;
    row.ok = a.ok() && has_meta;
    if (!a.ok() && !a.error.empty()) row.error = a.error;
    else if (!has_meta) row.error = tr("web.meta_no");
    view.apks.push_back(std::move(row));
  }
  return Response::html(page_upload(view));
}

Response Controller::checks_view(bool preflight) {
  IssuesPageView view;
  Snapshot snap = snapshot();
  if (preflight) {
    view.title = tr("ui.tab_preflight");
    view.intro = trf("web.preflight_intro", repo_.base.string());
    FdroidConfig conf = load_fdroid_config(repo_);
    PreflightInput pi;
    pi.repo = repo_;
    pi.conf = conf;
    pi.apks = &snap.apks;
    pi.policy = &cl_.cfg.policy;
    view.issues = run_preflight(pi);
  } else {
    view.title = tr("ui.tab_checks");
    if (snap.apks.empty()) {
      view.intro = tr("web.no_incoming");
    } else {
      view.intro = trf("web.checks_intro", snap.apks.size());
    }
    RepoState state = load_repo_state(repo_);
    std::vector<std::string> ids;
    for (const auto& s : snap.sets) ids.push_back(s.appid);
    auto meta = load_metadata_for(repo_, ids);
    CheckInput ci;
    ci.apks = &snap.apks;
    ci.state = &state;
    ci.metadata = &meta;
    ci.policy = &cl_.cfg.policy;
    ci.repo_name = repo_.name;
    view.issues = run_checks(ci);
  }
  view.blocks = count_issues(view.issues, Severity::Block);
  view.warns = count_issues(view.issues, Severity::Warn);
  view.oks = count_issues(view.issues, Severity::Ok);
  return Response::html(page_issues(view));
}

Response Controller::verify_view() {
  IssuesPageView view;
  view.title = tr("verify.title");
  RepoState st = load_repo_state(repo_);
  if (!st.ok) {
    view.error = trf("verify.index_invalid", st.index_path.string(), st.error);
    return Response::html(page_issues(view));
  }
  if (!st.exists) {
    view.error = tr("verify.index_missing");
    return Response::html(page_issues(view));
  }
  std::vector<ApkInfo> apks;
  for (const auto& [id, app] : st.apps) {
    for (const auto& [vc, v] : app.versions) {
      ApkInfo a;
      a.package = id;
      a.version_code = vc;
      a.version_name = v.version_name;
      a.sha256 = v.sha256;
      a.signer = v.signer;
      a.path = repo_dir_path(repo_) / v.file_name;
      a.size = v.size;
      apks.push_back(std::move(a));
    }
  }
  FdroidConfig conf = load_fdroid_config(repo_);
  view.intro = trf("web.verify_intro", st.index_path.string(), apks.size());
  view.issues = verify_publish(repo_, apks, conf, 0);
  view.blocks = count_issues(view.issues, Severity::Block);
  view.warns = count_issues(view.issues, Severity::Warn);
  view.oks = count_issues(view.issues, Severity::Ok);
  return Response::html(page_issues(view));
}

Response Controller::repo_view() {
  RepoView view;
  view.repo_name = repo_.name;
  view.base = repo_.base.string();
  view.artifacts = artifacts_.string();
  RepoState st = load_repo_state(repo_);
  if (!st.ok) {
    view.error = trf("verify.index_invalid", st.index_path.string(), st.error);
    return Response::html(page_repo(view));
  }
  std::vector<std::string> ids;
  for (const auto& [id, app] : st.apps) {
    (void)app;
    ids.push_back(id);
  }
  auto meta = load_metadata_for(repo_, ids);
  for (const auto& [id, app] : st.apps) {
    RepoRow row;
    row.appid = id;
    auto mit = meta.find(id);
    if (mit != meta.end()) row.name = mit->second.display_name();
    for (const auto& [vc, v] : app.versions) {
      if (vc >= row.latest_version_code) {
        row.latest_version_code = vc;
        row.latest_version_name = v.version_name;
        row.signer = v.signer;
      }
    }
    row.versions = app.versions.size();
    row.icons = app.icons.size();
    if (row.signer.size() > 16) row.signer = short_fingerprint(row.signer);
    view.apps.push_back(std::move(row));
  }
  return Response::html(page_repo(view));
}

Response Controller::settings_view(const std::string& notice_code,
                                   const std::string& error_code,
                                   const std::string& output) {
  SettingsView view;
  {
    std::lock_guard<std::mutex> lock(config_mu_);
    view.cfg = cl_.cfg;
  }
  view.config_path = cl_.path.string();
  view.notice = notice_text(notice_code);
  view.error = error_text(error_code);
  view.output = output;
  {
    std::lock_guard<std::mutex> lock(settings_mu_);
    if (!settings_output_.empty()) {
      if (view.output.empty()) view.output = settings_output_;
      settings_output_.clear();
    }
  }
  view.repo_name = repo_.name;
  view.repo_base = repo_.base.string();
  view.repo_config = repo_.config.string();
  view.repo_metadata = repo_.metadata.string();
  view.repo_dir = repo_.repo_dir.string();
  view.repo_unsigned = repo_.unsigned_dir.string();
  view.repo_index = repo_.index.string();
  view.repo_archive = repo_.archive.string();
  std::error_code ec;
  view.repo_exists = fs::is_directory(repo_.base, ec);
  FdroidConfig conf = load_fdroid_config(repo_);
  view.conf_ok = conf.ok;
  view.conf_error = conf.error;
  if (conf.ok) {
    view.repo_url = conf.get("repo_url");
    view.keyalias = conf.get("repo_keyalias");
    view.repo_pubkey = conf.get("repo_pubkey");
    fs::path ks = conf.keystore_path(repo_);
    view.keystore = ks.string();
    if (!ks.empty()) {
      view.keystore_exists = fs::exists(ks, ec);
      view.keystore_readable = view.keystore_exists && ::access(ks.c_str(), R_OK) == 0;
      struct stat sb;
      if (view.keystore_exists && ::stat(ks.c_str(), &sb) == 0) {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%04o", static_cast<unsigned>(sb.st_mode & 07777));
        view.keystore_mode = buf;
        view.keystore_perm_loose = (sb.st_mode & (S_IRWXG | S_IRWXO)) != 0;
      }
      view.can_create_key = view.repo_exists && !view.keystore_exists;
    }
  }
  return Response::html(page_settings(view));
}

Response Controller::settings_save(const Request& req) {
  Config cfg;
  {
    std::lock_guard<std::mutex> lock(config_mu_);
    cfg = cl_.cfg;
  }
  std::vector<std::string> errs;
  auto parse_int = [&](const char* name, int min_value, int* out) {
    std::string raw = trim(req.param(name));
    char* end = nullptr;
    errno = 0;
    long long v = std::strtoll(raw.c_str(), &end, 10);
    if (raw.empty() || errno != 0 || end == nullptr || *end != '\0' || v < min_value ||
        v > 1000000) {
      errs.push_back(std::string(tr("web.settings_bad_int")) + ": " + name);
      return;
    }
    *out = static_cast<int>(v);
  };
  auto pick = [&](const char* name, const std::vector<std::string>& allowed,
                  std::string* out) {
    std::string v = trim(req.param(name));
    if (std::find(allowed.begin(), allowed.end(), v) == allowed.end()) {
      errs.push_back(std::string(tr("web.settings_bad_value")) + ": " + name);
      return;
    }
    *out = v;
  };
  const std::vector<std::string> levels{"error", "warn", "ignore"};

  std::string artifacts = trim(req.param("artifacts"));
  if (artifacts.empty()) errs.push_back(tr("web.settings_bad_artifacts"));
  cfg.artifacts = expand_user(artifacts);
  parse_int("scan_depth", 0, &cfg.scan_depth);

  pick("metadata", levels, &cfg.policy.metadata);
  pick("metadata_fields", levels, &cfg.policy.metadata_fields);
  pick("signature", levels, &cfg.policy.signature);
  pick("unsigned_apk", {"error", "warn", "ignore", "sign"}, &cfg.policy.unsigned_apk);
  pick("signer_mismatch", levels, &cfg.policy.signer_mismatch);
  pick("downgrade", levels, &cfg.policy.downgrade);
  pick("duplicate", levels, &cfg.policy.duplicate);
  pick("debuggable", levels, &cfg.policy.debuggable);
  pick("file_name", levels, &cfg.policy.file_name);
  pick("target_sdk", levels, &cfg.policy.target_sdk);
  pick("metadata_build", levels, &cfg.policy.metadata_build);
  cfg.policy.allow_replace = req.param("allow_replace") == "1";
  cfg.policy.create_metadata = req.param("create_metadata") == "1";
  cfg.policy.auto_icon = req.param("auto_icon") == "1";
  cfg.policy.refresh_icon = req.param("refresh_icon") == "1";

  cfg.update.rename_apks = req.param("rename_apks") == "1";
  cfg.update.use_date_from_apk = req.param("use_date_from_apk") == "1";
  cfg.update.pretty = req.param("pretty") == "1";
  cfg.update.clean = req.param("clean") == "1";
  cfg.update.resize_icons = req.param("resize_icons") == "1";
  cfg.update.allow_disabled_algorithms = req.param("allow_disabled_algorithms") == "1";
  cfg.update.delete_unknown = req.param("delete_unknown") == "1";

  pick("detail", {"summary", "normal", "full"}, &cfg.ui.detail);
  parse_int("unchanged_fold", 0, &cfg.ui.unchanged_fold);
  pick("language", {"auto", "zh-CN", "en-US"}, &cfg.ui.language);
  cfg.ui.show_unchanged = req.param("show_unchanged") == "1";

  cfg.web.listen = trim(req.param("web_listen"));
  if (cfg.web.listen.empty()) {
    errs.push_back(std::string(tr("web.settings_bad_value")) + ": web_listen");
  }
  parse_int("max_upload_mb", 1, &cfg.web.max_upload_mb);
  parse_int("max_upload_files", 1, &cfg.web.max_upload_files);

  Repo* r = find_repo(cfg, repo_.name);
  if (r == nullptr && !cfg.repos.empty()) r = &cfg.repos.front();
  std::string edited_name = repo_.name;
  if (r == nullptr) {
    errs.push_back(tr("config.need_repo"));
  } else {
    const std::string old_name = r->name;
    r->name = trim(req.param("repo_name"));
    edited_name = r->name;
    r->base = expand_user(trim(req.param("repo_base")));
    r->config = expand_user(trim(req.param("repo_config")));
    r->metadata = expand_user(trim(req.param("repo_metadata")));
    r->repo_dir = expand_user(trim(req.param("repo_dir")));
    r->unsigned_dir = expand_user(trim(req.param("repo_unsigned")));
    r->index = expand_user(trim(req.param("repo_index")));
    r->archive = expand_user(trim(req.param("repo_archive")));
    auto require_path = [&](const fs::path& p, const char* field) {
      if (p.empty()) {
        errs.push_back(std::string(tr("web.settings_bad_value")) + ": " + field);
      }
    };
    require_path(r->base, "repo_base");
    require_path(r->config, "repo_config");
    require_path(r->metadata, "repo_metadata");
    require_path(r->repo_dir, "repo_dir");
    require_path(r->unsigned_dir, "repo_unsigned");
    require_path(r->index, "repo_index");
    require_path(r->archive, "repo_archive");
    if (cfg.default_repo == old_name || cfg.default_repo.empty()) cfg.default_repo = r->name;
  }
  std::vector<std::string> cfg_errs;
  validate_config(cfg, &cfg_errs);
  for (const auto& e : cfg_errs) errs.push_back(e);
  if (!errs.empty()) {
    std::string msg;
    for (const auto& e : errs) {
      if (!msg.empty()) msg += "; ";
      msg += e;
    }
    return Response::html(page_message(tr("web.settings_invalid"), msg), 400);
  }
  std::string err;
  if (!save_config(cfg, cl_.path, &err)) {
    return Response::html(page_message(tr("web.settings_invalid"), err), 500);
  }
  Repo updated;
  if (Repo* nr = find_repo(cfg, edited_name)) updated = *nr;
  else if (!cfg.repos.empty()) updated = cfg.repos.front();
  {
    std::lock_guard<std::mutex> lock(config_mu_);
    cl_.cfg = cfg;
    cl_.ok = true;
    repo_ = updated;
    artifacts_ = cfg.artifacts;
  }
  return Response::redirect("/settings?notice=settings_saved");
}

Response Controller::settings_action(const std::string& action, const Request& req) {
  if (action == "init-repo") {
    std::string out;
    if (repo_.base.empty()) {
      out = "repository base is empty";
    } else {
      std::error_code ec;
      fs::create_directories(repo_.base, ec);
      fs::create_directories(repo_metadata_dir(repo_), ec);
      fs::create_directories(repo_dir_path(repo_), ec);
      fs::create_directories(repo_unsigned_path(repo_), ec);
      if (ec) out = ec.message();
    }
    {
      std::lock_guard<std::mutex> lock(settings_mu_);
      settings_output_ = out.empty() ? std::string{} : out + "\n";
    }
    return Response::redirect(out.empty() ? "/settings?notice=repo_initialized"
                                          : "/settings?error=key_failed");
  }
  if (action == "create-key") {
    if (req.param("confirm") != "1") {
      return Response::redirect("/settings?error=confirm_required");
    }
    if (repo_.base.empty() || !fs::is_directory(repo_.base)) {
      std::lock_guard<std::mutex> lock(settings_mu_);
      settings_output_ = "repository base directory does not exist\n";
      return Response::redirect("/settings?error=key_failed");
    }
    auto res = run_capture({"fdroid", "update", "--create-key"}, repo_.base);
    std::string out = res.out;
    if (!res.err.empty()) {
      if (!out.empty() && out.back() != '\n') out += "\n";
      out += res.err;
    }
    {
      std::lock_guard<std::mutex> lock(settings_mu_);
      settings_output_ = out;
    }
    return Response::redirect(res.exit_code == 0 ? "/settings?notice=key_created"
                                                 : "/settings?error=key_failed");
  }
  return Response::html(page_message(tr("web.not_found_title"), tr("web.not_found_body")), 404);
}

Response Controller::language_switch(const std::string& code, const Request& req) {
  if (code != "zh-CN" && code != "en-US") {
    return Response::html(page_message(tr("web.bad_request"), tr("web.settings_bad_language")),
                          400);
  }
  std::string next = req.param("next");
  if (next.empty() || next[0] != '/' || (next.size() > 1 && next[1] == '/') ||
      next.find('\r') != std::string::npos || next.find('\n') != std::string::npos) {
    next = "/";
  }
  // Per-requester choice only: never rewrite the server configuration.
  Response r = Response::redirect(next);
  r.headers.emplace_back(
      "Set-Cookie",
      "frt_lang=" + code + "; Path=/; Max-Age=31536000; SameSite=Lax");
  return r;
}

}  // namespace frt::web


namespace frt::web {

int run_web(const WebOptions& opts) {
  ConfigLoad cl = load_config(opts.config);
  if (!cl.exists) {
    std::cerr << trf("err.no_config", cl.path.string()) << "\n";
    return 2;
  }
  if (!cl.ok) {
    std::cerr << trf("ui.config_error", cl.error) << "\n";
    return 2;
  }
  std::string name = opts.repo.empty() ? cl.cfg.default_repo : opts.repo;
  if (name.empty() && !cl.cfg.repos.empty()) name = cl.cfg.repos.front().name;
  Repo* repo = find_repo(cl.cfg, name);
  if (repo == nullptr) {
    std::cerr << trf("cli.repo_not_found", name) << "\n";
    return 2;
  }

  Controller controller(opts, cl, *repo);
  controller.scan();

  ServerOptions server_opts;
  server_opts.max_upload_bytes = controller.max_upload_bytes();
  server_opts.max_upload_files =
      static_cast<std::size_t>(std::max(1, cl.cfg.web.max_upload_files));
  server_opts.upload_tmp_dir = default_cache_root() / "web-tmp";

  std::string listen = opts.listen;
  if (listen.empty()) {
    listen = cl.cfg.web.listen.empty() ? "127.0.0.1:8080" : cl.cfg.web.listen;
  }
  Server server(listen,
                [&controller](const Request& req) { return controller.handle(req); },
                server_opts);
  std::string error;
  if (!server.start(&error)) {
    std::cerr << error << "\n";
    return 2;
  }
  std::cout << trf("web.listening", server.url(), repo->name, repo->base.string()) << "\n";
  std::cout.flush();
  server.run();
  controller.wait_for_jobs();
  return 0;
}

}  // namespace frt::web
