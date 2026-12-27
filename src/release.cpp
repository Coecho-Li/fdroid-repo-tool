#include "release.hpp"

#include <set>

#include "checks.hpp"
#include "exec.hpp"
#include "i18n.hpp"
#include "publish.hpp"
#include "repo_state.hpp"
#include "stage.hpp"
#include "yaml.hpp"

namespace frt {

bool build_release_inputs(const Repo& repo, const Config& cfg,
                          const std::vector<ApkInfo>& apks, ReleaseInputs* out,
                          std::string* error) {
  if (out == nullptr) return false;
  if (apks.empty()) {
    if (error) *error = tr("cli.no_apks");
    return false;
  }
  out->apks = apks;

  std::set<std::string> ids;
  for (const auto& a : apks) {
    if (!a.package.empty()) ids.insert(a.package);
  }
  std::vector<std::string> list(ids.begin(), ids.end());
  out->metadata = load_metadata_for(repo, list);
  out->state = load_repo_state(repo);
  if (!out->state.ok) {
    if (error) {
      *error = trf("verify.index_invalid", out->state.index_path.string(), out->state.error);
    }
    return false;
  }

  CheckInput ci;
  ci.apks = &out->apks;
  ci.state = &out->state;
  ci.metadata = &out->metadata;
  ci.policy = &cfg.policy;
  ci.repo_name = repo.name;
  out->issues = run_checks(ci);

  out->conf = load_fdroid_config(repo);
  PreflightInput pi;
  pi.repo = repo;
  pi.conf = out->conf;
  pi.apks = &out->apks;
  pi.policy = &cfg.policy;
  out->preflight = run_preflight(pi);

  DiffInput di;
  di.apks = &out->apks;
  di.state = &out->state;
  di.metadata = &out->metadata;
  di.repo_name = repo.name;
  di.create_metadata = cfg.policy.create_metadata;
  out->diff = build_diff(di);
  return true;
}

PublishOutcome publish_selected(const Repo& repo, const Config& cfg,
                                const FdroidConfig& conf, const RepoState& state,
                                const std::map<std::string, MetadataInfo>& metadata,
                                const std::vector<ApkInfo>& apks,
                                const std::function<void(std::string_view)>& sink) {
  PublishOutcome out;
  auto log = [&](std::string_view text) {
    out.log.append(text);
    if (sink) sink(text);
  };

  StageResult staged = stage_apks(apks);
  if (!staged.ok) {
    out.error = staged.error;
    log(out.error + "\n");
    return out;
  }

  PlanInput pi;
  pi.repo = repo;
  pi.apks = &staged.apks;
  pi.state = &state;
  pi.metadata = &metadata;
  pi.policy = &cfg.policy;
  pi.update = &cfg.update;
  PublishPlan plan = build_plan(pi);
  if (!plan.ok) {
    out.error = plan.error;
    log(out.error + "\n");
    cleanup_stage(staged.dir);
    return out;
  }

  log(tr("cli.plan") + "\n");
  log("  " + tr("publish.full_repo_note") + "\n");
  for (const auto& cp : plan.copies) {
    log("  cp  " + cp.src.string() + " -> " + cp.dst.string() + "\n");
  }
  if (plan.signs_unsigned) {
    log("  !   " + trf("publish.signs_unsigned", plan.unsigned_count) + "\n");
  }
  for (const auto& id : plan.create_metadata) {
    log("  " + trf("publish.meta_plan", id, metadata_path(repo, id).string()) + "\n");
  }
  for (const auto& op : plan.icons) {
    log("  " + trf("publish.icon_plan", op.appid, op.src.filename().string(), op.dst.string()) +
        "\n");
  }
  for (const auto& p : plan.removals) log("  rm  " + p.string() + " (duplicate)\n");
  if (plan.needs_replace) log("  ! " + tr("publish.confirm_replace") + "\n");

  auto stream = [&](std::string_view text) { log(text); };
  ExecResult er = execute_plan(plan, staged.apks, repo, conf, stream,
                               [&]() {
                                 return verify_publish(repo, staged.apks, conf, state.timestamp);
                               });
  out.verify = er.verify;
  for (const auto& i : out.verify) {
    if (i.sev == Severity::Ok) continue;
    const char* tag = i.sev == Severity::Block ? "ERROR" : "WARN";
    log(std::string("[") + tag + "] " + i.msg + "\n");
  }
  if (!er.all_ok) {
    out.error = er.error;
    out.rolled_back = er.rolled_back;
    log("\n" + trf("ui.publish_failed", er.error) + "\n");
    if (er.rolled_back) log(tr("publish.rolled_back") + "\n");
    cleanup_stage(staged.dir);
    return out;
  }

  out.ok = true;
  log("\n" + tr("cli.verified") + "\n");
  RepoState after = load_repo_state(repo);
  out.timestamp = after.timestamp;
  cleanup_stage(staged.dir);
  return out;
}

}  // namespace frt
