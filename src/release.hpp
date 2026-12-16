#pragma once

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "diff.hpp"
#include "model.hpp"

namespace frt {

// Everything needed to evaluate and publish one batch of APKs.  The CLI, the
// TUI and the web UI all go through this so the gates stay identical.
struct ReleaseInputs {
  std::vector<ApkInfo> apks;
  std::map<std::string, MetadataInfo> metadata;
  RepoState state;
  std::vector<Issue> issues;
  std::vector<Issue> preflight;
  FdroidConfig conf;
  DiffTree diff;
};

bool build_release_inputs(const Repo& repo, const Config& cfg,
                          const std::vector<ApkInfo>& apks, ReleaseInputs* out,
                          std::string* error);

struct PublishOutcome {
  bool ok = false;
  bool blocked = false;
  bool rolled_back = false;
  std::string error;
  std::vector<Issue> verify;
  std::string log;
  long long timestamp = 0;
};

// Stage, plan, execute and verify in one call.  Used by the web UI where the
// work happens on a background thread.  The returned log contains the command
// lines and the stdout/stderr of every fdroid invocation.
PublishOutcome publish_selected(const Repo& repo, const Config& cfg,
                                const FdroidConfig& conf, const RepoState& state,
                                const std::map<std::string, MetadataInfo>& metadata,
                                const std::vector<ApkInfo>& apks,
                                const std::function<void(std::string_view)>& sink = {});

}  // namespace frt
