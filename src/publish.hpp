#pragma once

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "diff.hpp"
#include "model.hpp"

namespace frt {

struct PreflightInput {
  Repo repo;
  FdroidConfig conf;
  const std::vector<ApkInfo>* apks = nullptr;
  const Policy* policy = nullptr;
};

std::vector<Issue> run_preflight(const PreflightInput& in);

struct PlanInput {
  Repo repo;
  const std::vector<ApkInfo>* apks = nullptr;
  const RepoState* state = nullptr;
  const std::map<std::string, MetadataInfo>* metadata = nullptr;
  const Policy* policy = nullptr;
  const UpdateConfig* update = nullptr;
};

struct CopyOp {
  fs::path src;
  fs::path dst;
  std::string appid;
  long long version_code = 0;
};

struct IconOp {
  fs::path src;  // APK snapshot
  fs::path dst;  // metadata/<appid>/en-US/icon.png
  std::string appid;
  long long version_code = 0;
  bool overwrite = false;
};

struct PublishPlan {
  bool ok = true;
  std::string error;
  std::vector<CopyOp> copies;
  // Byte-identical duplicate APK files already present in repo/ (for example
  // leftover <pkg>_<vc>_<signer>.apk files).  They are removed with a backup
  // entry so fdroid update does not fail with "is a duplicate of".
  std::vector<fs::path> removals;
  std::vector<Command> commands;
  // apps whose metadata file should be created before fdroid update
  std::vector<std::string> create_metadata;
  // launcher icons to extract into metadata/<appid>/en-US/icon.png
  std::vector<IconOp> icons;
  bool auto_icon = false;
  bool resize_icons = false;
  // fdroid update rebuilds the whole repository index; these flags can also
  // rename or delete APKs outside the selected batch, so rollback snapshots
  // the repository root files as well.
  bool mutates_repo_apks = false;
  bool full_repo_update = true;
  bool needs_replace = false;
  bool signs_unsigned = false;
  int unsigned_count = 0;
};

PublishPlan build_plan(const PlanInput& in);

struct ExecResult {
  std::vector<CommandResult> results;
  std::vector<Issue> verify;
  bool all_ok = true;
  bool rolled_back = false;
  std::string error;
};

using VerifyCallback = std::function<std::vector<Issue>()>;

ExecResult execute_plan(const PublishPlan& plan, const std::vector<ApkInfo>& apks,
                        const Repo& repo, const FdroidConfig& conf,
                        const std::function<void(std::string_view)>& sink,
                        const VerifyCallback& verify = {});

std::vector<Issue> verify_publish(const Repo& repo, const std::vector<ApkInfo>& apks,
                                  const FdroidConfig& conf, long long previous_timestamp);

// A process-wide lock for a repository working directory.  fdroid update does
// not lock, so two concurrent publishes would race on repo/ and the index.
class RepoLock {
 public:
  RepoLock() = default;
  ~RepoLock();
  RepoLock(const RepoLock&) = delete;
  RepoLock& operator=(const RepoLock&) = delete;
  bool acquire(const fs::path& base, std::string* error);
  bool held() const { return fd_ >= 0; }

 private:
  int fd_ = -1;
  fs::path path_;
};

fs::path default_cache_root();

}  // namespace frt
