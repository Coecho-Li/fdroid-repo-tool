#include "diff.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

#include "apk.hpp"
#include "i18n.hpp"

namespace frt {
namespace {

ChangeNode* child_of(ChangeNode& parent, ChangeNode::Kind k, const std::string& name) {
  for (auto& c : parent.children) {
    if (c.kind == k && c.name == name) return &c;
  }
  ChangeNode n;
  n.kind = k;
  n.name = name;
  parent.children.push_back(std::move(n));
  return &parent.children.back();
}

Change version_change(const RepoState* st, const ApkInfo& a) {
  if (st == nullptr || !st->ok || !st->exists) return Change::Added;
  auto app = st->apps.find(a.package);
  if (app == st->apps.end()) return Change::Added;
  auto v = app->second.versions.find(a.version_code);
  if (v == app->second.versions.end()) return Change::Added;
  if (!v->second.sha256.empty() && !a.sha256.empty()) {
    return v->second.sha256 == a.sha256 ? Change::Unchanged : Change::Modified;
  }
  return Change::Unchanged;
}

void recount(const ChangeNode& n, DiffTree& tree) {
  if (n.kind == ChangeNode::Kind::File || n.kind == ChangeNode::Kind::Metadata) {
    switch (n.change) {
      case Change::Added: ++tree.added; break;
      case Change::Modified: ++tree.modified; break;
      case Change::Unchanged: ++tree.unchanged; break;
      default: break;
    }
  }
  for (const auto& c : n.children) recount(c, tree);
}

bool has_visible_change(const ChangeNode& n, const FoldPolicy& pol) {
  if (n.change != Change::Unchanged) return true;
  for (const auto& c : n.children) {
    if (has_visible_change(c, pol)) return true;
  }
  return false;
}

bool child_visible(const ChangeNode& c, const FoldPolicy& pol) {
  if (c.kind == ChangeNode::Kind::Index) return pol.detail == "full";
  return true;
}

void walk(const ChangeNode& n, int depth, const std::string& path, const FoldPolicy& pol,
          bool force, std::vector<DiffRow>& rows) {
  if (pol.detail == "summary" && n.kind == ChangeNode::Kind::Version) return;
  if (pol.collapsed && pol.collapsed->count(path)) return;

  std::vector<const ChangeNode*> changed, unchanged;
  for (const auto& c : n.children) {
    if (!child_visible(c, pol)) continue;
    if (c.change == Change::Unchanged) unchanged.push_back(&c);
    else changed.push_back(&c);
  }
  for (const auto* c : changed) {
    rows.push_back(DiffRow{depth + 1, c, false, 0});
    if (c->kind != ChangeNode::Kind::File && c->kind != ChangeNode::Kind::Index &&
        c->kind != ChangeNode::Kind::Metadata) {
      walk(*c, depth + 1, path + "/" + c->name, pol, force, rows);
    }
  }
  if ((!pol.show_unchanged && !force) || (pol.unchanged_fold == 0 && !force)) return;
  if (!force && pol.unchanged_fold >= 0 &&
      static_cast<int>(unchanged.size()) > pol.unchanged_fold) {
    rows.push_back(DiffRow{depth + 1, nullptr, true, static_cast<int>(unchanged.size())});
    return;
  }
  for (const auto* c : unchanged) rows.push_back(DiffRow{depth + 1, c, false, 0});
}

}  // namespace

const char* change_symbol(Change c) {
  switch (c) {
    case Change::Added: return "+";
    case Change::Modified: return "*";
    case Change::Deleted: return "-";
    default: return " ";
  }
}

int change_rank(Change c) {
  switch (c) {
    case Change::Deleted: return 4;
    case Change::Modified: return 2;
    case Change::Added: return 1;
    default: return 0;
  }
}

Change max_change(Change a, Change b) { return change_rank(a) >= change_rank(b) ? a : b; }

std::string human_size(std::uint64_t bytes) {
  static const char* unit[] = {"B", "KiB", "MiB", "GiB"};
  double v = static_cast<double>(bytes);
  int u = 0;
  while (v >= 1024.0 && u < 3) {
    v /= 1024.0;
    ++u;
  }
  if (u == 0) return std::to_string(bytes) + " B";
  char buf[32];
  std::snprintf(buf, sizeof buf, "%.1f %s", v, unit[u]);
  return buf;
}

DiffTree build_diff(const DiffInput& in) {
  DiffTree tree;
  if (in.apks == nullptr) return tree;
  const RepoState* st = in.state;

  ChangeNode root;
  root.kind = ChangeNode::Kind::Repo;
  root.name = in.repo_name.empty() ? "repo" : in.repo_name;

  // Group the selected APKs by app, preserving the sorted order from scan.
  std::map<std::string, std::vector<const ApkInfo*>> by_app;
  for (const auto& a : *in.apks) {
    if (a.package.empty()) continue;
    by_app[a.package].push_back(&a);
  }

  for (auto& [id, list] : by_app) {
    ChangeNode* app = child_of(root, ChangeNode::Kind::App, id);
    const MetadataInfo* m = nullptr;
    if (in.metadata != nullptr) {
      auto it = in.metadata->find(id);
      if (it != in.metadata->end()) m = &it->second;
    }
    app->meta = (m && !m->display_name().empty()) ? m->display_name() : std::string{};

    // Metadata is only shown when it will be created or when it is missing;
    // an existing file is an input to fdroid update, not a published file.
    auto* meta = child_of(*app, ChangeNode::Kind::Metadata, "metadata/" + id + ".yml");
    if (m != nullptr && m->exists) {
      meta->change = Change::Unchanged;
      meta->meta = tr("diff.meta_ok");
    } else if (in.create_metadata) {
      meta->change = Change::Added;
      meta->meta = tr("diff.meta_create");
    } else {
      meta->change = Change::Modified;
      meta->meta = tr("diff.meta_missing");
    }

    for (const ApkInfo* a : list) {
      std::string vname = a->version_name.empty() ? std::string("?") : a->version_name;
      std::string vkey = std::to_string(a->version_code) + " (" + vname + ")";
      ChangeNode* ver = child_of(*app, ChangeNode::Kind::Version, vkey);
      Change c = version_change(st, *a);
      ver->change = c;
      ver->meta = human_size(a->size);

      ChangeNode* file = child_of(*ver, ChangeNode::Kind::File,
                                  apk_canonical_name(a->package, a->version_code));
      file->change = c;
      file->meta = human_size(a->size);

      ChangeNode* idx = child_of(*ver, ChangeNode::Kind::Index,
                                 "packages/" + a->package + "/" + std::to_string(a->version_code));
      idx->change = c;
      idx->meta = short_fingerprint(a->sha256);
    }

    app->change = Change::Unchanged;
    for (const auto& c : app->children) app->change = max_change(app->change, c.change);
    for (const auto& ver : app->children) {
      if (ver.kind != ChangeNode::Kind::Version) continue;
      for (const auto& c : ver.children) app->change = max_change(app->change, c.change);
    }
  }

  if (root.children.empty()) return tree;
  std::sort(root.children.begin(), root.children.end(),
            [](const ChangeNode& a, const ChangeNode& b) { return a.name < b.name; });
  for (auto& app : root.children) {
    std::sort(app.children.begin(), app.children.end(),
              [](const ChangeNode& a, const ChangeNode& b) {
                if (a.kind != b.kind) return static_cast<int>(a.kind) < static_cast<int>(b.kind);
                return a.name < b.name;
              });
    for (auto& ver : app.children) {
      if (ver.kind != ChangeNode::Kind::Version) continue;
      std::sort(ver.children.begin(), ver.children.end(),
                [](const ChangeNode& a, const ChangeNode& b) {
                  if (a.kind != b.kind) return static_cast<int>(a.kind) < static_cast<int>(b.kind);
                  return a.name < b.name;
                });
    }
  }
  root.change = Change::Unchanged;
  for (const auto& app : root.children) root.change = max_change(root.change, app.change);
  recount(root, tree);
  tree.roots.push_back(std::move(root));
  return tree;
}

NodeStats node_stats(const ChangeNode& n) {
  NodeStats s;
  if (n.kind == ChangeNode::Kind::File) {
    ++s.total;
    if (n.change != Change::Unchanged) ++s.changed;
    return s;
  }
  if (n.kind == ChangeNode::Kind::Index || n.kind == ChangeNode::Kind::Metadata) return s;
  for (const auto& c : n.children) {
    auto cs = node_stats(c);
    s.changed += cs.changed;
    s.total += cs.total;
  }
  return s;
}

std::vector<DiffRow> flatten_diff(const DiffTree& tree, const FoldPolicy& pol,
                                  bool force_show_unchanged) {
  std::vector<DiffRow> rows;
  for (const auto& root : tree.roots) {
    if (!force_show_unchanged && !has_visible_change(root, pol)) continue;
    rows.push_back(DiffRow{0, &root, false, 0});
    walk(root, 0, root.name, pol, force_show_unchanged, rows);
  }
  return rows;
}

std::vector<std::string> render_diff_text(const DiffTree& tree, const FoldPolicy& pol) {
  std::vector<std::string> out;
  for (const auto& row : flatten_diff(tree, pol)) {
    std::string indent(static_cast<std::size_t>(row.depth) * 2, ' ');
    if (row.fold) {
      out.push_back(indent + trf("diff.fold", row.fold_count));
      continue;
    }
    const ChangeNode& n = *row.node;
    bool leaf = n.kind == ChangeNode::Kind::File || n.kind == ChangeNode::Kind::Index ||
                n.kind == ChangeNode::Kind::Metadata;
    std::string line = indent;
    if (leaf) {
      line += change_symbol(n.change);
      line += ' ';
    } else if (n.change == Change::Unchanged) {
      line += "· ";
    } else {
      line += "  ";
    }
    if (n.kind == ChangeNode::Kind::Index) {
      line += trf("diff.index", n.name, n.meta);
    } else if (n.kind == ChangeNode::Kind::App) {
      line += n.name;
      if (!n.meta.empty()) line += "  " + n.meta;
      auto st = node_stats(n);
      line += "  " + trf("diff.pkg_stats", st.changed, st.total);
    } else {
      line += n.name;
      if (!leaf) line += "/";
      if (!n.meta.empty()) line += "  " + n.meta;
    }
    out.push_back(std::move(line));
  }
  return out;
}

}  // namespace frt
