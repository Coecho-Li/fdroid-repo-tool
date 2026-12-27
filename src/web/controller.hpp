#pragma once

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "config.hpp"
#include "model.hpp"
#include "publish.hpp"
#include "release.hpp"
#include "scan.hpp"
#include "web/http.hpp"
#include "web/pages.hpp"

namespace frt::web {

struct WebOptions {
  fs::path config;
  std::string repo;
  fs::path artifacts;
  std::string listen;  // empty: use [web].listen or 127.0.0.1:8080
};

struct Job {
  std::string id;
  std::string kind = "publish";  // publish | upload | metadata | rescan
  std::string appid;
  std::string upload_id;
  std::string result_url;
  mutable std::mutex mu;
  bool running = true;
  bool ok = false;
  bool rolled_back = false;
  int progress = 0;
  std::string error;
  std::string log;
  long long created = 0;
  std::vector<Issue> verify;

  void append(std::string_view text) {
    std::lock_guard<std::mutex> lock(mu);
    if (log.size() < 2 * 1024 * 1024) log.append(text);
  }
};

struct UploadFileInfo {
  std::string name;
  fs::path path;
  std::string field;
  std::string content_type;
  std::uint64_t size = 0;
  std::string appid;
  long long version_code = 0;
  std::string version_name;
  std::string error;
};

struct Upload {
  std::string id;
  long long created = 0;
  std::string status = "uploaded";  // scanning | ready | failed | published
  std::string error;
  std::uint64_t bytes = 0;
  std::vector<UploadFileInfo> files;
  std::vector<ApkInfo> apks;
  mutable std::mutex mu;
};

struct Preview {
  std::string id;
  long long created = 0;
  std::string upload_id;
  std::string appid;
  bool blocked = false;
  bool needs_ack = false;
  bool replace = false;
  bool allow_replace = false;
  std::string confirm_text;
  bool plan_ok = true;
  std::string plan_error;
  std::vector<std::string> warnings;
  ReleaseInputs ri;
  PublishPlan plan;
  mutable std::mutex mu;
};

struct Snapshot {
  std::vector<ApkInfo> apks;
  std::vector<AppSet> sets;
};

class Controller {
 public:
  Controller(WebOptions opts, ConfigLoad cl, Repo repo);

  void scan();
  Response handle(const Request& req);
  Response handle_html(const Request& req);
  Response handle_api(const Request& req);
  void wait_for_jobs();

  Snapshot snapshot() const;
  const AppSet* find_set(const Snapshot& snap, const std::string& appid) const;
  std::vector<std::size_t> apks_for(const Snapshot& snap, const std::string& appid) const;
  const ApkInfo* newest_apk(const Snapshot& snap, const std::string& appid) const;

  std::string next_job_id();
  std::string next_upload_id();
  std::string next_preview_id();
  std::shared_ptr<Job> find_job(const std::string& id) const;
  std::shared_ptr<Upload> find_upload(const std::string& id) const;
  std::shared_ptr<Preview> find_preview(const std::string& id);
  std::shared_ptr<Upload> store_upload(const std::vector<const UploadedFile*>& files,
                                       std::string* error);
  std::shared_ptr<Job> start_upload_scan(std::shared_ptr<Upload> up,
                                         const std::string& result_url);
  std::shared_ptr<Preview> make_preview(const std::vector<ApkInfo>& selected,
                                        const std::string& upload_id,
                                        const std::string& appid_hint, std::string* error);
  std::shared_ptr<Job> create_job(const std::string& kind, const std::string& appid,
                                  const std::string& upload_id, const std::string& result_url,
                                  bool exclusive_publish, std::string* error_code,
                                  std::string* error_message);
  bool publish_running_locked() const;
  fs::path upload_root() const;
  std::uint64_t max_upload_bytes() const;

  // HTML views (implemented in app.cpp).
  HomeView home_view(const std::string& notice_code);
  Response new_view(const std::string& appid, const std::vector<std::string>& errors);
  Response save_new(const Request& req);
  Response app_view(const std::string& appid, const std::string& notice_code,
                    const std::vector<std::string>& errors);
  Response save_app(const Request& req, const std::string& appid);
  Response sources_view(const std::string& error_code);
  Response create_preview(const Request& req);
  Response preview_view(const std::string& preview_id, const std::string& notice_code,
                        const std::string& error_code);
  Response preview_for_app(const std::string& appid);
  Response publish(const Request& req);
  Response job_view(const std::string& id);
  Response jobs_view();
  Response uploads_view(const std::string& notice_code, const std::string& error_code);
  Response upload_create(const Request& req);
  Response upload_view(const std::string& id, const std::string& notice_code,
                       const std::string& error_code);
  Response checks_view(bool preflight);
  Response verify_view();
  Response repo_view();
  Response settings_view(const std::string& notice_code, const std::string& error_code,
                         const std::string& output);
  Response settings_save(const Request& req);
  Response settings_action(const std::string& action, const Request& req);
  Response language_switch(const std::string& code, const Request& req);

  WebOptions opts_;
  ConfigLoad cl_;
  Repo repo_;
  fs::path artifacts_;

  mutable std::mutex snap_mu_;
  std::vector<ApkInfo> apks_;
  std::vector<AppSet> sets_;

  mutable std::mutex jobs_mu_;
  std::map<std::string, std::shared_ptr<Job>> jobs_;
  std::atomic<unsigned long long> job_seq_{0};

  std::mutex metadata_mu_;
  mutable std::mutex config_mu_;
  mutable std::mutex settings_mu_;
  std::string settings_output_;

  mutable std::mutex uploads_mu_;
  std::map<std::string, std::shared_ptr<Upload>> uploads_;
  std::atomic<unsigned long long> upload_seq_{0};

  std::mutex previews_mu_;
  std::map<std::string, std::shared_ptr<Preview>> previews_;
  std::atomic<unsigned long long> preview_seq_{0};
};

}  // namespace frt::web
