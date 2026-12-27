#pragma once

#include <map>
#include <string>
#include <vector>

#include "model.hpp"

namespace frt {

struct CheckInput {
  const std::vector<ApkInfo>* apks = nullptr;
  const RepoState* state = nullptr;
  const std::map<std::string, MetadataInfo>* metadata = nullptr;
  const Policy* policy = nullptr;
  std::string repo_name;
};

std::vector<Issue> run_checks(const CheckInput& in);
bool has_blocking(const std::vector<Issue>& issues);
int count_issues(const std::vector<Issue>& issues, Severity sev);
// Localized actionable remediation for a blocking issue; empty for non-block
// issues or unknown codes (falls back to a generic suggestion for blocks).
std::string issue_suggestion(const Issue& issue);

inline Severity policy_severity(const std::string& v, Severity fallback) {
  if (v == "error") return Severity::Block;
  if (v == "warn") return Severity::Warn;
  if (v == "ignore") return Severity::Ok;
  return fallback;
}

// Warn issues that represent a real policy decision and therefore require an
// explicit acknowledgement in non-interactive mode.
bool needs_acknowledgement(const std::vector<Issue>& issues);

bool is_valid_appid(const std::string& id);
std::string canonical_fingerprint(const std::string& s);

}  // namespace frt
