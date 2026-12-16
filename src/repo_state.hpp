#pragma once

#include <string>

#include "model.hpp"

namespace frt {

// Read repo/index-v2.json.  A missing index is not a parse error: it means the
// repository has never been published.  `ok` stays true in that case so the
// first publish can be previewed, while `exists` tells the caller which case it
// is in.
RepoState load_repo_state(const Repo& repo);

// Read only the published app ids and newest versionCodes.  A lightweight
// alternative used by the maintenance screen.
std::map<std::string, long long> published_latest(const RepoState& st);

}  // namespace frt
