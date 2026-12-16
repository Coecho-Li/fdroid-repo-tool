#pragma once

#include <map>
#include <set>
#include <string>
#include <vector>

#include "model.hpp"

namespace frt {

struct DiffInput {
  const std::vector<ApkInfo>* apks = nullptr;
  const RepoState* state = nullptr;
  const std::map<std::string, MetadataInfo>* metadata = nullptr;
  std::string repo_name;
  bool create_metadata = false;
};

DiffTree build_diff(const DiffInput& in);

struct FoldPolicy {
  int unchanged_fold = 15;
  bool show_unchanged = true;
  std::string detail = "normal";  // summary | normal | full
  std::set<std::string>* collapsed = nullptr;
};

struct DiffRow {
  int depth = 0;
  const ChangeNode* node = nullptr;
  bool fold = false;
  int fold_count = 0;
};

struct NodeStats {
  int changed = 0;
  int total = 0;
};

NodeStats node_stats(const ChangeNode& n);
std::vector<DiffRow> flatten_diff(const DiffTree& tree, const FoldPolicy& pol,
                                  bool force_show_unchanged = false);
std::vector<std::string> render_diff_text(const DiffTree& tree, const FoldPolicy& pol);

const char* change_symbol(Change c);
int change_rank(Change c);
Change max_change(Change a, Change b);
std::string human_size(std::uint64_t bytes);

}  // namespace frt
