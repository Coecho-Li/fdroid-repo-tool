#include "client/render.hpp"

#include <algorithm>
#include <cstdio>
#include <iomanip>
#include <iostream>
#include <sstream>

#include "client/json_util.hpp"
#include "client/messages.hpp"

namespace frt::client {
namespace {

std::string change_symbol(const std::string& change) {
  if (change == "added") return "+";
  if (change == "modified") return "~";
  if (change == "deleted") return "-";
  return "=";
}

std::string severity_mark(const std::string& sev) {
  if (sev == "block") return "x";
  if (sev == "warn") return "!";
  return "+";
}

bool node_has_changes(const Json& node) {
  if (jstr(node, "change", "unchanged") != "unchanged") return true;
  const Json* children = node.find("children");
  if (!children || !children->is_array()) return false;
  for (const auto& child : children->items()) {
    if (node_has_changes(child)) return true;
  }
  return false;
}

void node_counts(const Json& node, int* changed, int* total) {
  const std::string kind = jstr(node, "kind");
  if (kind == "file") {
    ++*total;
    if (jstr(node, "change", "unchanged") != "unchanged") ++*changed;
    return;
  }
  if (kind == "index") return;
  const Json* children = node.find("children");
  if (!children || !children->is_array()) return;
  for (const auto& child : children->items()) node_counts(child, changed, total);
}

void print_tree_node(const Json& node, int depth, bool show_unchanged, std::ostream& out) {
  if (!show_unchanged && !node_has_changes(node)) return;
  const std::string kind = jstr(node, "kind");
  const std::string change = jstr(node, "change", "unchanged");
  const bool leaf = kind == "file" || kind == "index" || kind == "metadata";
  std::string line(static_cast<std::size_t>(depth) * 2, ' ');
  if (leaf) {
    line += change_symbol(change);
    line += ' ';
  } else if (change == "unchanged") {
    line += ". ";
  } else {
    line += "  ";
  }
  if (kind == "index") {
    std::string meta = jstr(node, "meta");
    std::string name = jstr(node, "name");
    line += ctrf("c.tree.index", meta.empty() ? name : meta + " " + name);
  } else {
    line += jstr(node, "name");
    if (!leaf) line += "/";
    const std::string meta = jstr(node, "meta");
    if (!meta.empty()) line += "  " + meta;
    if (!leaf && kind != "repo") {
      int changed = 0;
      int total = 0;
      node_counts(node, &changed, &total);
      line += "  " + ctrf("c.tree.files_changed", changed, total);
    }
  }
  out << line << "\n";
  if (leaf) return;
  const Json* children = node.find("children");
  if (!children || !children->is_array()) return;
  for (const auto& child : children->items()) {
    print_tree_node(child, depth + 1, show_unchanged, out);
  }
}

void print_issues(const Json& list, std::ostream& out) {
  if (!list.is_array()) return;
  for (const auto& issue : list.items()) {
    const std::string sev = jstr(issue, "severity");
    if (sev == "ok") continue;
    out << "    [" << severity_mark(sev) << "] " << jstr(issue, "message");
    const std::string file = jstr(issue, "file");
    if (!file.empty()) out << "  (" << file << ")";
    out << "\n";
    const std::string detail = jstr(issue, "detail");
    if (!detail.empty()) out << "        " << detail << "\n";
    const std::string suggestion = jstr(issue, "suggestion");
    if (!suggestion.empty()) {
      out << "        " << ctrf("c.preview.suggestion", suggestion) << "\n";
    }
  }
}

}  // namespace

std::string human_bytes(std::uint64_t bytes) {
  static const char* units[] = {"B", "KiB", "MiB", "GiB", "TiB"};
  double value = static_cast<double>(bytes);
  std::size_t unit = 0;
  while (value >= 1024.0 && unit + 1 < sizeof(units) / sizeof(units[0])) {
    value /= 1024.0;
    ++unit;
  }
  char buf[64];
  if (unit == 0) {
    std::snprintf(buf, sizeof(buf), "%llu B", static_cast<unsigned long long>(bytes));
  } else {
    std::snprintf(buf, sizeof(buf), "%.1f %s", value, units[unit]);
  }
  return buf;
}

std::string status_label(const std::string& status) {
  if (status == "scanning") return ctr("c.label.scanning");
  if (status == "uploaded") return ctr("c.label.uploaded");
  if (status == "ready") return ctr("c.label.ready");
  if (status == "failed") return ctr("c.label.failed");
  if (status == "published") return ctr("c.label.published");
  return status;
}

std::string set_status_label(const std::string& status) {
  if (status == "new") return ctr("c.label.new");
  if (status == "upgrade") return ctr("c.label.upgrade");
  if (status == "downgrade") return ctr("c.label.downgrade");
  if (status == "same") return ctr("c.label.same");
  if (status == "published") return ctr("c.label.published");
  return status;
}

std::string job_state_label(const std::string& state) {
  if (state == "queued") return ctr("c.label.queued");
  if (state == "running") return ctr("c.label.running");
  if (state == "done") return ctr("c.label.done");
  if (state == "failed") return ctr("c.label.failed");
  return state;
}

std::string job_kind_label(const std::string& kind) {
  if (kind == "upload") return ctr("c.label.upload");
  if (kind == "publish") return ctr("c.label.publish");
  if (kind == "metadata") return ctr("c.label.metadata");
  if (kind == "rescan") return ctr("c.label.rescan");
  return kind;
}

void print_info(const Json& info, std::ostream& out) {
  out << jstr(info, "name", "fdroid-repo-tool") << " " << jstr(info, "version", "unknown") << "\n";
  out << ctrf("c.info.api_version", jint(info, "api_version")) << "\n";
  out << ctrf("c.info.features", join(jstrs(info, "features"), ", ")) << "\n";
  if (const Json* limits = info.find("limits"); limits && limits->is_object()) {
    if (limits->contains("max_upload_bytes")) {
      out << ctrf("c.info.max_upload", human_bytes(juint(*limits, "max_upload_bytes"))) << "\n";
    }
    if (limits->contains("max_json_bytes")) {
      out << ctrf("c.info.max_json", human_bytes(juint(*limits, "max_json_bytes"))) << "\n";
    }
    if (limits->contains("max_files")) {
      out << ctrf("c.info.max_files", jint(*limits, "max_files")) << "\n";
    }
  }
  if (const Json* repo = info.find("repo"); repo && repo->is_object()) {
    out << ctrf("c.info.repo", jstr(*repo, "name"), jstr(*repo, "base")) << "\n";
  }
}

void print_repos(const Json& root, std::ostream& out) {
  const Json* repos = root.find("repos");
  if (!repos || !repos->is_array() || repos->items().empty()) {
    out << ctr("c.repos.none") << "\n";
    return;
  }
  out << ctr("c.repos.title") << "\n";
  for (const auto& repo : repos->items()) {
    out << "  " << (jbool(repo, "active") ? "* " : "  ") << jstr(repo, "name");
    if (jbool(repo, "default")) out << " (" << ctr("c.default") << ")";
    out << "  " << jstr(repo, "base") << "\n";
    out << "      " << ctrf("c.repos.published", jint(repo, "published_apps"));
    if (jbool(repo, "index_ok")) out << "  " << ctr("c.repos.index_ok");
    else out << "  " << ctr("c.repos.index_bad");
    out << "\n";
    const std::string error = jstr(repo, "error");
    if (!error.empty()) out << "      " << ctrf("c.repos.error", error) << "\n";
  }
}

void print_apps(const Json& root, std::ostream& out) {
  const Json* apps = root.find("apps");
  if (!apps || !apps->is_array() || apps->items().empty()) {
    out << ctr("c.apps.none") << "\n";
    return;
  }
  out << ctr("c.apps.title") << "\n";
  out << "  " << std::left << std::setw(30) << ctr("c.apps.name") << " "
      << std::setw(18) << ctr("c.apps.version") << " "
      << std::setw(10) << ctr("c.apps.header") << " "
      << std::setw(9) << ctr("c.apps.meta") << " " << std::setw(5) << ctr("c.apps.apk")
      << " " << ctr("c.apps.published") << "\n";
  for (const auto& app : apps->items()) {
    const std::string vc = std::to_string(jint(app, "version_code"));
    const std::string version = jstr(app, "version_name", "-") + " (" + vc + ")";
    out << "  " << std::left << std::setw(30) << jstr(app, "appid") << " "
        << std::setw(18) << version << " " << std::setw(10)
        << set_status_label(jstr(app, "status")) << " " << std::setw(9)
        << (jbool(app, "has_metadata") ? (jbool(app, "metadata_ok") ? ctr("c.yes") : "!") : ctr("c.no"))
        << " " << std::setw(5) << (jbool(app, "apk_ok") ? ctr("c.yes") : ctr("c.no"))
        << " " << (jbool(app, "published") ? ctr("c.yes") : ctr("c.no")) << "\n";
  }
}

void print_metadata(const Json& m, std::ostream& out) {
  out << ctrf("c.metadata.exists", jbool(m, "exists") ? ctr("c.yes") : ctr("c.no")) << "\n";
  out << ctrf("c.metadata.ok", jbool(m, "ok") ? ctr("c.yes") : ctr("c.no")) << "\n";
  if (!jstr(m, "error").empty()) out << ctrf("c.metadata.error", jstr(m, "error")) << "\n";
  auto field = [&](const char* label, const char* key) {
    std::string v = jstr(m, key);
    if (v.empty()) v = ctr("c.app.missing");
    out << "  " << ctrf("c.metadata.field", label, v) << "\n";
  };
  field("Name", "name");
  field("Summary", "summary");
  field("Description", "description");
  field("License", "license");
  const auto cats = jstrs(m, "categories");
  out << "  " << ctrf("c.metadata.field", "Categories",
                      cats.empty() ? ctr("c.app.missing") : join(cats, ", ")) << "\n";
  field("SourceCode", "source_code");
  field("IssueTracker", "issue_tracker");
  field("WebSite", "website");
  field("AuthorName", "author_name");
  field("CurrentVersionCode", "current_version_code");
  if (const Json* builds = m.find("builds"); builds && builds->is_array() && !builds->items().empty()) {
    out << "  " << ctr("c.metadata.builds") << "\n";
    for (const auto& b : builds->items()) {
      out << ctrf("c.metadata.build_line", jint(b, "version_code"), jstr(b, "version_name")) << "\n";
    }
  }
}

void print_app(const Json& app, std::ostream& out) {
  const std::string appid = jstr(app, "appid");
  out << ctrf("c.app.title", appid) << "\n";
  out << "  " << ctrf("c.app.name", jstr(app, "name", appid)) << "\n";
  out << "  " << ctrf("c.app.status", set_status_label(jstr(app, "status"))) << "\n";
  out << "  " << ctrf("c.app.metadata",
                     jbool(app, "has_metadata") ? ctr("c.yes") : ctr("c.no"),
                     jbool(app, "metadata_ok") ? ctr("c.yes") : ctr("c.no"))
      << "\n";
  if (!jstr(app, "metadata_error").empty()) {
    out << "  " << ctrf("c.app.metadata_error", jstr(app, "metadata_error")) << "\n";
  }
  if (const Json* meta = app.find("metadata"); meta && meta->is_object()) {
    out << "  " << ctr("c.app.metadata_fields") << "\n";
    std::ostringstream ms;
    print_metadata(*meta, ms);
    std::istringstream is(ms.str());
    std::string line;
    while (std::getline(is, line)) out << "    " << line << "\n";
  }
  if (const Json* apks = app.find("apks"); apks && apks->is_array() && !apks->items().empty()) {
    out << "  " << ctr("c.app.apks") << "\n";
    for (const auto& a : apks->items()) {
      out << "    " << jstr(a, "filename") << "  " << ctrf("c.app.version_code", jint(a, "version_code"))
          << "  " << ctrf("c.app.version_name", jstr(a, "version_name")) << "  "
          << ctrf("c.app.size", human_bytes(juint(a, "size"))) << "  "
          << (jbool(a, "unsigned") ? "unsigned" : jstr(a, "signer")) << "\n";
      if (!jstr(a, "error").empty()) out << "      " << jstr(a, "error") << "\n";
    }
  }
  if (const Json* pub = app.find("published"); pub && pub->is_array() && !pub->items().empty()) {
    out << "  " << ctr("c.app.published") << "\n";
    for (const auto& v : pub->items()) {
      out << "    " << ctrf("c.app.version_code", jint(v, "version_code")) << "  "
          << ctrf("c.app.version_name", jstr(v, "version_name")) << "  "
          << jstr(v, "file_name") << "  " << ctrf("c.app.size", human_bytes(juint(v, "size")))
          << "\n";
    }
  }
}

void print_uploads(const Json& root, std::ostream& out) {
  const Json* uploads = root.find("uploads");
  if (!uploads || !uploads->is_array() || uploads->items().empty()) {
    out << ctr("c.uploads.none") << "\n";
    return;
  }
  out << ctr("c.uploads.title") << "\n";
  out << "  " << std::left << std::setw(22) << ctr("c.uploads.id") << " "
      << std::setw(22) << ctr("c.uploads.created") << " " << std::setw(10)
      << ctr("c.uploads.status") << " " << std::right << std::setw(5) << ctr("c.uploads.files")
      << " " << std::setw(5) << ctr("c.uploads.apks") << " " << std::setw(9)
      << ctr("c.uploads.size") << "\n";
  for (const auto& u : uploads->items()) {
    out << "  " << std::left << std::setw(22) << jstr(u, "id") << " " << std::setw(22)
        << jstr(u, "created_at") << " " << std::setw(10) << status_label(jstr(u, "status"))
        << " " << std::right << std::setw(5) << jint(u, "files") << " " << std::setw(5)
        << jint(u, "apks") << " " << std::setw(9) << human_bytes(juint(u, "bytes")) << "\n";
    const std::string error = jstr(u, "error");
    if (!error.empty()) out << ctrf("c.uploads.error_line", error) << "\n";
  }
}

void print_upload_detail(const Json& u, std::ostream& out) {
  out << ctrf("c.upload.title", jstr(u, "id")) << "\n";
  out << "  " << ctrf("c.upload.created", jstr(u, "created_at")) << "\n";
  out << "  " << ctrf("c.upload.status", status_label(jstr(u, "status"))) << "\n";
  if (!jstr(u, "error").empty()) out << "  " << ctrf("c.upload.error", jstr(u, "error")) << "\n";
  out << "  " << ctrf("c.upload.bytes", human_bytes(juint(u, "bytes")), juint(u, "bytes")) << "\n";
  if (const Json* files = u.find("files"); files && files->is_array()) {
    out << "  " << ctr("c.upload.files") << "\n";
    for (const auto& f : files->items()) {
      std::string extra = jstr(f, "error");
      if (extra.empty()) {
        extra = jstr(f, "appid") + " " + std::to_string(jint(f, "version_code"));
      }
      out << ctrf("c.upload.file_line", jstr(f, "name"), human_bytes(juint(f, "size")), extra)
          << "\n";
    }
  }
  if (const Json* apks = u.find("apks"); apks && apks->is_array() && !apks->items().empty()) {
    out << "  " << ctr("c.upload.apks") << "\n";
    for (const auto& a : apks->items()) {
      std::string label = jstr(a, "label");
      if (label.empty()) label = jstr(a, "package");
      out << ctrf("c.upload.apk_line", jstr(a, "package"), jstr(a, "version_name"),
                  jint(a, "version_code"), label)
          << "\n";
    }
  }
}

void print_preview(const Json& p, bool show_unchanged, std::ostream& out) {
  out << ctrf("c.preview.title", jstr(p, "id")) << "\n";
  if (!jstr(p, "upload_id").empty()) out << "  " << ctrf("c.preview.upload", jstr(p, "upload_id")) << "\n";
  if (!jstr(p, "appid").empty()) out << "  " << ctrf("c.preview.app", jstr(p, "appid")) << "\n";
  out << "  " << ctrf("c.preview.created", jstr(p, "created_at")) << "\n";
  out << "  " << ctrf("c.preview.expires", jstr(p, "expires_at")) << "\n";
  const bool blocked = jbool(p, "blocked");
  out << "  " << ctrf("c.preview.status",
                     blocked ? ctr("c.preview.status_blocked") : ctr("c.preview.status_ready"));
  if (jbool(p, "needs_ack")) out << ctr("c.preview.needs_ack");
  if (jbool(p, "replace")) out << ctr("c.preview.replace");
  out << "\n";
  if (jbool(p, "replace") && !jbool(p, "allow_replace")) {
    out << ctr("c.preview.replace_disabled") << "\n";
  }
  if (jbool(p, "replace") && !jstr(p, "confirm_text").empty()) {
    out << "  " << ctrf("c.preview.confirm", jstr(p, "confirm_text")) << "\n";
  }
  if (!jstr(p, "plan_error").empty()) {
    out << "  " << ctrf("c.preview.plan_error", jstr(p, "plan_error")) << "\n";
  }
  const auto warnings = jstrs(p, "warnings");
  if (!warnings.empty()) {
    out << "  " << ctr("c.preview.warnings") << "\n";
    for (const auto& w : warnings) out << "    ! " << w << "\n";
  }
  if (const Json* checks = p.find("checks"); checks && checks->is_object()) {
    out << "  " << ctrf("c.preview.checks", jint(*checks, "oks"), jint(*checks, "warns"),
                       jint(*checks, "blocks")) << "\n";
  }
  if (const Json* issues = p.find("issues")) print_issues(*issues, out);
  if (const Json* pre = p.find("preflight"); pre && pre->is_array() && !pre->items().empty()) {
    out << "  " << ctr("c.preview.preflight") << "\n";
    print_issues(*pre, out);
  }
  if (const Json* diff = p.find("diff"); diff && diff->is_object()) {
    out << ctrf("c.preview.diff", jint(*diff, "added"), jint(*diff, "modified"), 0,
                jint(*diff, "unchanged")) << "\n";
    const Json* tree = diff->find("tree");
    if (tree && tree->is_array()) {
      std::ostringstream tree_out;
      for (const auto& root : tree->items()) print_tree_node(root, 2, show_unchanged, tree_out);
      if (!tree_out.str().empty()) out << tree_out.str();
      else if (!show_unchanged) out << ctr("c.preview.no_visible_changes") << "\n";
    }
  }
  if (const Json* apks = p.find("apks"); apks && apks->is_array() && !apks->items().empty()) {
    out << "  " << ctr("c.preview.apks") << "\n";
    for (const auto& a : apks->items()) {
      out << "    " << jstr(a, "package") << " " << jstr(a, "version_name") << " ("
          << jint(a, "version_code") << ")  " << human_bytes(juint(a, "size")) << "\n";
    }
  }
  if (const Json* copies = p.find("copies"); copies && copies->is_array() && !copies->items().empty()) {
    out << "  " << ctr("c.preview.copies") << "\n";
    for (const auto& c : copies->items()) {
      out << "    " << jstr(c, "src") << " -> " << jstr(c, "dst") << "\n";
    }
  }
  if (const Json* meta = p.find("create_metadata"); meta && meta->is_array() && !meta->items().empty()) {
    out << "  " << ctr("c.preview.create_metadata") << "\n";
    for (const auto& m : meta->items()) out << "    " << m.as_string() << "\n";
  }
  if (const Json* icons = p.find("icons"); icons && icons->is_array() && !icons->items().empty()) {
    out << "  " << ctr("c.preview.icons") << "\n";
    for (const auto& i : icons->items()) {
      out << "    " << jstr(i, "appid") << ": " << jstr(i, "src") << " -> " << jstr(i, "dst")
          << "\n";
    }
  }
  if (jbool(p, "signs_unsigned")) {
    out << "  " << ctrf("c.preview.signs_unsigned", jint(p, "unsigned_count")) << "\n";
  }
  if (const Json* cmds = p.find("commands"); cmds && cmds->is_array() && !cmds->items().empty()) {
    out << "  " << ctr("c.preview.commands") << "\n";
    for (const auto& c : cmds->items()) {
      out << "    " << (jbool(c, "destructive") ? "! " : "  ") << jstr(c, "display") << "\n";
    }
  }
}

void print_job(const Json& job, bool show_log, std::ostream& out) {
  out << ctrf("c.job.title", jstr(job, "id")) << "\n";
  out << "  " << ctrf("c.job.kind", job_kind_label(jstr(job, "kind"))) << "\n";
  out << "  " << ctrf("c.job.state", job_state_label(jstr(job, "state"))) << "\n";
  if (job.contains("progress")) out << "  " << ctrf("c.job.progress", jint(job, "progress")) << "\n";
  if (!jstr(job, "created_at").empty()) out << "  " << ctrf("c.job.created", jstr(job, "created_at")) << "\n";
  if (!jstr(job, "upload_id").empty()) out << "  " << ctrf("c.job.upload", jstr(job, "upload_id")) << "\n";
  if (!jstr(job, "error").empty()) out << "  " << ctrf("c.job.error", jstr(job, "error")) << "\n";
  if (jbool(job, "rolled_back")) out << "  " << ctr("c.job.rolled_back") << "\n";
  if (job.contains("ok")) out << "  " << ctrf("c.job.ok", jbool(job, "ok") ? ctr("c.yes") : ctr("c.no")) << "\n";
  if (const Json* result = job.find("result"); result && result->is_object()) {
    const std::string url = jstr(*result, "url");
    if (!url.empty()) out << "  " << ctrf("c.job.result", url) << "\n";
    const std::string upload_id = jstr(*result, "upload_id");
    if (!upload_id.empty()) out << "  " << ctrf("c.job.upload", upload_id) << "\n";
  }
  if (const Json* verify = job.find("verify"); verify && verify->is_array() && !verify->items().empty()) {
    out << "  " << ctr("c.job.verify") << "\n";
    print_issues(*verify, out);
  }
  if (show_log) {
    const std::string log = jstr(job, "log");
    if (!log.empty()) {
      out << "  " << ctr("c.job.log") << "\n" << log;
      if (log.back() != '\n') out << "\n";
    }
  }
}

}  // namespace frt::client
