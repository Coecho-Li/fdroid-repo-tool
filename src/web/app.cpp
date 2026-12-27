#include "app.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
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
  return {};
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
  const std::string& path = req.path;
  if (path == "/") {
    if (req.method != "GET") return Response::text("method not allowed\n", 405);
    if (req.param("rescan") == "1") scan();
    return Response::html(page_home(home_view(req.param("notice"))));
  }
  if (path == "/new") {
    if (req.method == "GET") return new_view(req.param("appid"), {});
    if (req.method == "POST") return save_new(req);
    return Response::text("method not allowed\n", 405);
  }
  if (path == "/publish") {
    if (req.method != "POST") return Response::text("method not allowed\n", 405);
    return publish(req);
  }
  static const std::string app_prefix = "/app/";
  if (path.rfind(app_prefix, 0) == 0) {
    std::string id = path.substr(app_prefix.size());
    if (req.method == "GET") return app_view(id, req.param("notice"), {});
    if (req.method == "POST") return save_app(req, id);
    return Response::text("method not allowed\n", 405);
  }
  static const std::string preview_prefix = "/preview/";
  if (path.rfind(preview_prefix, 0) == 0) {
    if (req.method != "GET") return Response::text("method not allowed\n", 405);
    return preview_view(path.substr(preview_prefix.size()), req.param("notice"),
                        req.param("error"));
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

Response Controller::preview_view(const std::string& appid, const std::string& notice_code,
                                  const std::string& error_code) {
  if (!is_valid_appid(appid)) {
    return Response::html(page_message(tr("web.bad_request"), tr("web.bad_appid")), 400);
  }
  Snapshot snap = snapshot();
  MetadataInfo meta = load_metadata(repo_, appid);
  if (!meta.exists) {
    return Response::redirect("/new?appid=" + url_encode(appid));
  }
  const ApkInfo* apk = newest_apk(snap, appid);
  if (apk == nullptr) {
    return Response::html(page_message(tr("web.no_apks_title"),
                                       trf("web.no_apks_for_app", appid)),
                          404);
  }
  if (!apk->ok()) {
    return Response::html(page_message(tr("web.no_apks_title"),
                                       trf("web.apk_error", apk->path.string(), apk->error)),
                          400);
  }

  std::vector<ApkInfo> selected{*apk};
  ReleaseInputs ri;
  std::string err;
  if (!build_release_inputs(repo_, cl_.cfg, selected, &ri, &err)) {
    return Response::html(page_message(tr("ui.error"), err), 500);
  }

  PreviewView view;
  view.id = appid;
  view.notice = notice_text(notice_code);
  if (error_code == "blocked") view.error = tr("web.blocked_hint");
  PreviewApk pa;
  pa.appid = apk->package;
  pa.version_name = apk->version_name;
  pa.apk_path = apk->path.string();
  pa.size = human_size(apk->size);
  pa.version_code = apk->version_code;
  view.apks.push_back(std::move(pa));

  FoldPolicy fp;
  fp.show_unchanged = true;
  fp.unchanged_fold = 8;
  fp.detail = "normal";
  std::ostringstream diff;
  for (const auto& line : render_diff_text(ri.diff, fp)) diff << line << "\n";
  view.diff = diff.str();
  view.issues = ri.issues;
  view.preflight = ri.preflight;
  view.blocks = count_issues(ri.issues, Severity::Block) +
                count_issues(ri.preflight, Severity::Block);
  view.warns = count_issues(ri.issues, Severity::Warn) +
               count_issues(ri.preflight, Severity::Warn);
  view.oks = count_issues(ri.issues, Severity::Ok) +
             count_issues(ri.preflight, Severity::Ok);

  PlanInput pi;
  pi.repo = repo_;
  pi.apks = &ri.apks;
  pi.state = &ri.state;
  pi.metadata = &ri.metadata;
  pi.policy = &cl_.cfg.policy;
  PublishPlan plan = build_plan(pi);
  view.blocked = view.blocks > 0 || !plan.ok ||
                 (plan.needs_replace && !cl_.cfg.policy.allow_replace);
  for (const auto& cp : plan.copies) {
    view.plan.push_back("cp  " + cp.src.string() + " -> " + cp.dst.string());
  }
  if (plan.signs_unsigned) {
    view.plan.push_back("! " + trf("publish.signs_unsigned", plan.unsigned_count));
  }
  for (const auto& id : plan.create_metadata) {
    view.plan.push_back(trf("publish.meta_plan", id, metadata_path(repo_, id).string()));
  }
  for (const auto& op : plan.icons) {
    view.plan.push_back(
        trf("publish.icon_plan", op.appid, op.src.filename().string(), op.dst.string()));
  }
  for (const auto& c : plan.commands) {
    view.plan.push_back("$   " + (c.display.empty() ? display_argv(c.argv) : c.display));
  }
  if (plan.needs_replace) view.plan.push_back("! " + tr("publish.confirm_replace"));
  if (!plan.ok) view.plan.push_back(plan.error);
  return Response::html(page_preview(view));
}

Response Controller::publish(const Request& req) {
  std::string appid = trim(req.param("appid"));
  if (!is_valid_appid(appid)) {
    return Response::html(page_message(tr("web.bad_request"), tr("web.bad_appid")), 400);
  }
  Snapshot snap = snapshot();
  const ApkInfo* apk = newest_apk(snap, appid);
  if (apk == nullptr || !apk->ok()) {
    return Response::html(page_message(tr("web.no_apks_title"),
                                       trf("web.no_apks_for_app", appid)),
                          400);
  }
  std::vector<ApkInfo> selected{*apk};
  ReleaseInputs ri;
  std::string err;
  if (!build_release_inputs(repo_, cl_.cfg, selected, &ri, &err)) {
    return Response::html(page_message(tr("ui.error"), err), 500);
  }
  int blocks = count_issues(ri.issues, Severity::Block) +
               count_issues(ri.preflight, Severity::Block);
  if (blocks > 0) {
    return Response::redirect("/preview/" + url_encode(appid) + "?error=blocked");
  }

  std::string error_code;
  std::string error_message;
  auto job = create_job("publish", appid, "", "/job/", true, &error_code, &error_message);
  if (!job) {
    return Response::html(page_message(tr("web.busy_title"), tr("web.busy_body")), 409);
  }

  Repo repo = repo_;
  Config cfg = cl_.cfg;
  FdroidConfig conf = ri.conf;
  RepoState state = ri.state;
  auto metadata = ri.metadata;
  auto apks = ri.apks;
  std::string id = job->id;
  std::thread([job, repo, cfg, conf, state, metadata, apks]() mutable {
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

  return Response::redirect("/job/" + url_encode(id));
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
    view.running = job->running;
    view.ok = job->ok;
    view.rolled_back = job->rolled_back;
    view.error = job->error;
    view.log = job->log;
    view.verify = job->verify;
  }
  return Response::html(page_job(view));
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
