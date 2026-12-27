#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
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
#include "ui/app.hpp"
#include "web/app.hpp"
#include "yaml.hpp"

namespace frt {
namespace {

struct Options {
  std::string command;
  fs::path config;
  std::string repo;
  fs::path artifacts;
  fs::path base;
  std::vector<fs::path> apks;
  std::string lang;
  std::string listen;
  bool all = false;
  bool yes = false;
  bool dry_run = false;
  bool json = false;
  bool help = false;
  bool version = false;
};

Options parse_args(int argc, char** argv) {
  Options o;
  std::vector<std::string> args(argv + 1, argv + argc);
  for (std::size_t i = 0; i < args.size(); ++i) {
    const std::string& a = args[i];
    auto take = [&](const char*) -> std::string {
      if (i + 1 >= args.size()) {
        std::cerr << trf("cli.unknown_command", a) << "\n";
        std::exit(2);
      }
      return args[++i];
    };
    if (a == "--config") o.config = expand_user(take("--config"));
    else if (a.rfind("--config=", 0) == 0) o.config = expand_user(a.substr(9));
    else if (a == "--repo") o.repo = take("--repo");
    else if (a.rfind("--repo=", 0) == 0) o.repo = a.substr(7);
    else if (a == "--artifacts") o.artifacts = expand_user(take("--artifacts"));
    else if (a.rfind("--artifacts=", 0) == 0) o.artifacts = expand_user(a.substr(12));
    else if (a == "--base") o.base = expand_user(take("--base"));
    else if (a.rfind("--base=", 0) == 0) o.base = expand_user(a.substr(7));
    else if (a == "--apk") o.apks.push_back(expand_user(take("--apk")));
    else if (a.rfind("--apk=", 0) == 0) o.apks.push_back(expand_user(a.substr(6)));
    else if (a == "--lang") o.lang = take("--lang");
    else if (a.rfind("--lang=", 0) == 0) o.lang = a.substr(7);
    else if (a == "--listen") o.listen = take("--listen");
    else if (a.rfind("--listen=", 0) == 0) o.listen = a.substr(9);
    else if (a == "--all") o.all = true;
    else if (a == "--yes" || a == "-y") o.yes = true;
    else if (a == "--dry-run" || a == "-n") o.dry_run = true;
    else if (a == "--json") o.json = true;
    else if (a == "--help" || a == "-h") o.help = true;
    else if (a == "--version" || a == "-V") o.version = true;
    else if (!a.empty() && a[0] == '-') {
      std::cerr << trf("cli.unknown_command", a) << "\n";
      std::exit(2);
    } else if (o.command.empty()) {
      o.command = a;
    } else {
      // Bare arguments after a command are treated as APK paths; this makes
      // `fdroid-repo-tool check foo.apk` work without --apk.
      o.apks.push_back(expand_user(a));
    }
  }
  if (o.command.empty()) o.command = "ui";
  return o;
}

void print_issue(const Issue& i) {
  const char* tag = i.sev == Severity::Block ? "ERROR" : (i.sev == Severity::Warn ? "WARN " : "OK   ");
  std::cout << "  [" << tag << "] " << i.msg << "\n";
  if (!i.detail.empty() && i.detail != i.msg) std::cout << "          " << i.detail << "\n";
  const std::string hint = issue_suggestion(i);
  if (!hint.empty()) std::cout << "          " << trf("issue.suggestion", hint) << "\n";
}

void print_issues(const std::vector<Issue>& issues, bool show_ok = false) {
  for (const auto& i : issues) {
    if (i.sev == Severity::Ok && !show_ok) continue;
    print_issue(i);
  }
}

bool load_repo_or_report(ConfigLoad& cl, const Options& o, Repo*& repo) {
  if (!cl.exists) {
    std::cerr << trf("err.no_config", cl.path.string()) << "\n";
    return false;
  }
  if (!cl.ok) {
    std::cerr << trf("ui.config_error", cl.error) << "\n";
    return false;
  }
  std::string name = o.repo.empty() ? cl.cfg.default_repo : o.repo;
  if (name.empty() && !cl.cfg.repos.empty()) name = cl.cfg.repos.front().name;
  repo = find_repo(cl.cfg, name);
  if (repo == nullptr) {
    std::cerr << trf("cli.repo_not_found", name) << "\n";
    return false;
  }
  return true;
}

int cmd_scan(ConfigLoad& cl, const Options& o, Repo& repo) {
  fs::path dir = o.artifacts.empty() ? cl.cfg.artifacts : o.artifacts;
  std::vector<ApkInfo> apks;
  if (!o.apks.empty()) {
    for (const auto& p : o.apks) apks.push_back(read_apk(p, true));
  } else {
    if (dir.empty()) {
      std::cerr << tr("cli.no_artifacts") << "\n";
      return 2;
    }
    apks = scan_apks(dir, cl.cfg.scan_depth, true);
  }
  auto sets = group_apks(apks);
  RepoState st = load_repo_state(repo);
  if (o.json) {
    std::cout << "{\"repo\":" << json_quote(repo.name) << ",\"apps\":[";
    bool first = true;
    for (const auto& s : sets) {
      if (!first) std::cout << ",";
      first = false;
      std::cout << "{\"appid\":" << json_quote(s.appid) << ",\"versionCode\":"
                << s.newest_version_code << ",\"versionName\":"
                << json_quote(s.newest_version_name) << ",\"status\":"
                << json_quote(tr(set_status_key(compare_with_repo(s, apks, st)))) << ",\"apks\":[";
      bool f2 = true;
      for (std::size_t idx : s.apks) {
        const ApkInfo& a = apks[idx];
        if (!f2) std::cout << ",";
        f2 = false;
        std::cout << "{\"path\":" << json_quote(a.path.string()) << ",\"versionCode\":"
                  << a.version_code << ",\"sha256\":" << json_quote(a.sha256)
                  << ",\"size\":" << a.size << ",\"signed\":"
                  << (a.signature_ok ? "true" : "false") << ",\"signer\":"
                  << json_quote(a.signer) << ",\"error\":" << json_quote(a.error) << "}";
      }
      std::cout << "]}";
    }
    std::cout << "]}\n";
  } else {
    std::cout << trf("sources.dir", o.apks.empty() ? dir.string() : tr("sources.explicit")) << "\n";
    std::cout << trf("cli.scanned", apks.size(), sets.size()) << "\n";
    for (const auto& s : sets) {
      const ApkInfo& a = apks[s.apks.front()];
      std::cout << "  " << s.appid << "  " << s.newest_version_name << " ("
                << s.newest_version_code << ")  "
                << tr(set_status_key(compare_with_repo(s, apks, st))) << "  "
                << (a.signature_ok ? short_fingerprint(a.signer) : tr("sources.no_signer"))
                << "\n";
      if (!a.error.empty()) std::cout << "      " << a.error << "\n";
    }
  }
  return 0;
}

bool build_inputs(const Options& o, ConfigLoad& cl, Repo& repo, ReleaseInputs& ri,
                  std::string* error) {
  fs::path art = o.artifacts.empty() ? cl.cfg.artifacts : o.artifacts;
  if (art.empty() && o.apks.empty()) {
    *error = tr("cli.no_artifacts");
    return false;
  }
  std::vector<ApkInfo> apks;
  if (!o.apks.empty()) {
    for (const auto& p : o.apks) apks.push_back(read_apk(p, true));
  } else {
    apks = scan_apks(art, cl.cfg.scan_depth, true);
  }
  return build_release_inputs(repo, cl.cfg, apks, &ri, error);
}

void print_report(const ReleaseInputs& ri) {
  std::cout << tr("diff.title") << "\n";
  FoldPolicy fp;
  fp.show_unchanged = true;
  fp.unchanged_fold = 8;
  for (const auto& line : render_diff_text(ri.diff, fp)) std::cout << "  " << line << "\n";
  std::cout << "\n" << trf("diff.summary", ri.diff.added, ri.diff.modified, ri.diff.unchanged)
            << "\n\n";
  std::cout << tr("ui.tab_checks") << "\n";
  print_issues(ri.issues, false);
  std::cout << "\n" << tr("preflight.title") << "\n";
  print_issues(ri.preflight, false);
  std::cout << "\n"
            << trf("cli.issues", count_issues(ri.issues, Severity::Block) +
                                     count_issues(ri.preflight, Severity::Block),
                   count_issues(ri.issues, Severity::Warn) +
                       count_issues(ri.preflight, Severity::Warn),
                   count_issues(ri.issues, Severity::Ok) + count_issues(ri.preflight, Severity::Ok))
            << "\n";
}

bool confirm(const std::string& prompt) {
  if (!isatty(STDIN_FILENO)) return false;
  std::cout << prompt << " [y/N] " << std::flush;
  std::string line;
  if (!std::getline(std::cin, line)) return false;
  std::transform(line.begin(), line.end(), line.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return line == "y" || line == "yes";
}

int cmd_check(ConfigLoad& cl, const Options& o, Repo& repo, bool release_mode) {
  ReleaseInputs ri;
  std::string err;
  if (!build_inputs(o, cl, repo, ri, &err)) {
    std::cerr << err << "\n";
    return 2;
  }
  int blocks = count_issues(ri.issues, Severity::Block) + count_issues(ri.preflight, Severity::Block);
  int warns = count_issues(ri.issues, Severity::Warn) + count_issues(ri.preflight, Severity::Warn);
  if (release_mode) {
    print_report(ri);
  } else {
    std::cout << tr("ui.tab_checks") << "\n";
    print_issues(ri.issues, false);
    std::cout << "\n" << tr("preflight.title") << "\n";
    print_issues(ri.preflight, false);
    int oks = count_issues(ri.issues, Severity::Ok) + count_issues(ri.preflight, Severity::Ok);
    std::cout << "\n" << trf("cli.issues", blocks, warns, oks) << "\n";
  }
  return blocks > 0 ? 1 : 0;
}

int cmd_release(ConfigLoad& cl, const Options& o, Repo& repo) {
  ReleaseInputs ri;
  std::string err;
  if (!build_inputs(o, cl, repo, ri, &err)) {
    std::cerr << err << "\n";
    return 2;
  }
  print_report(ri);

  int blocks = count_issues(ri.issues, Severity::Block) + count_issues(ri.preflight, Severity::Block);
  if (blocks > 0) {
    std::cerr << trf("cli.blocked", blocks) << "\n";
    return 1;
  }
  // Freeze the selected APKs in a private snapshot.  The build directory may
  // be rewritten while fdroid runs, and every later step must see the exact
  // bytes that were validated.
  StageResult staged = stage_apks(ri.apks);
  if (!staged.ok) {
    std::cerr << staged.error << "\n";
    return 1;
  }

  PlanInput pi;
  pi.repo = repo;
  pi.apks = &staged.apks;
  pi.state = &ri.state;
  pi.metadata = &ri.metadata;
  pi.policy = &cl.cfg.policy;
  pi.update = &cl.cfg.update;
  PublishPlan plan = build_plan(pi);
  if (!plan.ok) {
    std::cerr << plan.error << "\n";
    cleanup_stage(staged.dir);
    return 1;
  }

  std::cout << "\n" << tr("cli.plan") << "\n";
  std::cout << "  " << tr("publish.full_repo_note") << "\n";
  std::cout << "  " << trf("cli.selected", ri.apks.size()) << "\n";
  for (const auto& cp : plan.copies) {
    std::cout << "  cp  " << cp.src.string() << " -> " << cp.dst.string() << "\n";
  }
  if (plan.signs_unsigned) {
    std::cout << "  !   " << trf("publish.signs_unsigned", plan.unsigned_count) << "\n";
  }
  for (const auto& id : plan.create_metadata) {
    std::cout << "  " << trf("publish.meta_plan", id, metadata_path(repo, id).string()) << "\n";
  }
  for (const auto& op : plan.icons) {
    std::cout << "  " << trf("publish.icon_plan", op.appid, op.src.filename().string(),
                             op.dst.string())
              << "\n";
  }
  for (const auto& p : plan.removals) {
    std::cout << "  rm  " << p.string() << " (duplicate)\n";
  }
  for (const auto& c : plan.commands) {
    std::cout << "  $   " << (c.display.empty() ? display_argv(c.argv) : c.display) << "\n";
  }
  if (plan.needs_replace) std::cout << "  ! " << tr("publish.confirm_replace") << "\n";

  if (o.dry_run) {
    std::cout << "\n" << tr("cli.dry_run") << "\n";
    cleanup_stage(staged.dir);
    return 0;
  }

  bool ack_needed = needs_acknowledgement(ri.issues) || needs_acknowledgement(ri.preflight);
  if (!o.yes) {
    if (!isatty(STDIN_FILENO)) {
      std::cerr << tr("cli.need_confirm") << "\n";
      cleanup_stage(staged.dir);
      return 2;
    }
    if (ack_needed) {
      int total_warns = count_issues(ri.issues, Severity::Warn) +
                        count_issues(ri.preflight, Severity::Warn);
      std::cout << trf("cli.ack_warn", total_warns) << "\n";
    }
    if (!confirm(trf("publish.confirm", ri.apks.size(), repo.name))) {
      std::cerr << tr("cli.aborted") << "\n";
      cleanup_stage(staged.dir);
      return 2;
    }
  }

  auto sink = [](std::string_view s) {
    std::cout << s;
    std::cout.flush();
  };
  ExecResult er = execute_plan(plan, staged.apks, repo, ri.conf, sink,
                               [&]() {
                                 return verify_publish(repo, staged.apks, ri.conf,
                                                       ri.state.timestamp);
                               });
  if (!er.verify.empty()) print_issues(er.verify, false);
  if (!er.all_ok) {
    std::cerr << "\n" << trf("ui.publish_failed", er.error) << "\n";
    if (er.rolled_back) std::cerr << tr("publish.rolled_back") << "\n";
    cleanup_stage(staged.dir);
    return 1;
  }
  cleanup_stage(staged.dir);
  std::cout << tr("cli.verified") << "\n";
  return 0;
}

int cmd_verify(const Options& o, Repo& repo) {
  RepoState st = load_repo_state(repo);
  if (!st.ok) {
    std::cerr << trf("verify.index_invalid", st.index_path.string(), st.error) << "\n";
    return 1;
  }
  if (!st.exists) {
    std::cerr << tr("verify.index_missing") << "\n";
    return 1;
  }
  std::vector<ApkInfo> apks;
  for (const auto& [id, app] : st.apps) {
    for (const auto& [vc, v] : app.versions) {
      ApkInfo a;
      a.package = id;
      a.version_code = vc;
      a.version_name = v.version_name;
      a.sha256 = v.sha256;
      a.signer = v.signer;
      a.path = repo_dir_path(repo) / v.file_name;
      a.size = v.size;
      apks.push_back(std::move(a));
    }
  }
  FdroidConfig conf = load_fdroid_config(repo);
  auto issues = verify_publish(repo, apks, conf, 0);
  print_issues(issues, false);
  int blocks = count_issues(issues, Severity::Block);
  if (blocks > 0) {
    std::cerr << trf("cli.verify_failed", blocks) << "\n";
    return 1;
  }
  std::cout << tr("cli.verified") << "\n";
  (void)o;
  return 0;
}

int cmd_list(ConfigLoad& cl) {
  if (!cl.exists) {
    std::cerr << trf("err.no_config", cl.path.string()) << "\n";
    return 2;
  }
  if (!cl.ok) {
    std::cerr << trf("ui.config_error", cl.error) << "\n";
    return 2;
  }
  if (cl.cfg.repos.empty()) {
    std::cout << tr("cli.no_repos") << "\n";
    return 0;
  }
  for (const auto& r : cl.cfg.repos) {
    RepoState st = load_repo_state(r);
    std::cout << trf("cli.repo_line", r.name, r.base.string(),
                     st.exists ? trf("config.repo_apps", st.apps.size()) : tr("ui.repo_unpublished"))
              << "\n";
  }
  return 0;
}

int cmd_init(const Options& o, ConfigLoad& cl) {
  (void)cl;
  fs::path path = o.config.empty() ? default_config_path() : o.config;
  std::error_code ec;
  if (fs::exists(path, ec) && !o.yes) {
    std::cerr << trf("config.exists", path.string()) << "\n";
    return 2;
  }
  Config cfg;
  cfg.artifacts = fs::current_path();
  Repo r;
  r.base = o.base.empty() ? fs::current_path() : o.base;
  r.name = o.repo.empty() ? r.base.filename().string() : o.repo;
  if (r.name.empty()) r.name = "fdroid";
  cfg.repos.push_back(r);
  cfg.default_repo = r.name;
  std::string err;
  if (!save_config(cfg, path, &err)) {
    std::cerr << err << "\n";
    return 2;
  }
  std::cout << trf("config.init_created", path.string()) << "\n";
  std::error_code dir_ec;
  fs::create_directories(r.base / "metadata", dir_ec);
  fs::create_directories(r.base / "repo", dir_ec);
  if (!dir_ec) {
    std::cout << trf("config.init_layout", (r.base / "metadata").string(),
                     (r.base / "repo").string())
              << "\n";
    std::cout << tr("config.init_key_hint") << "\n";
  }
  return 0;
}

}  // namespace
}  // namespace frt

int main(int argc, char** argv) {
  using namespace frt;
  // Resolve --lang before parsing so parse errors and --help are localized.
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "--lang" && i + 1 < argc) {
      set_language_setting(argv[i + 1]);
      break;
    }
    if (a.rfind("--lang=", 0) == 0) {
      set_language_setting(a.substr(7));
      break;
    }
  }
  Options o = parse_args(argc, argv);
  ConfigLoad cl;
  if (!o.version) cl = load_config(o.config);
  std::string lang = o.lang;
  if (lang.empty() && cl.ok) lang = cl.cfg.ui.language;
  set_language_setting(lang.empty() ? "auto" : lang);

  if (o.help) {
    std::cout << tr("cli.usage") << "\n";
    return 0;
  }
  if (o.version) {
    std::cout << "fdroid-repo-tool " << FRT_VERSION << "\n";
    return 0;
  }

  if (o.command == "init") return cmd_init(o, cl);
  if (o.command == "list") return cmd_list(cl);

  Repo* repo = nullptr;
  if (!load_repo_or_report(cl, o, repo)) return 2;

  if (o.command == "ui") {
    UiOptions ui;
    ui.config = cl.path;
    ui.repo = repo->name;
    ui.artifacts = o.artifacts;
    return run_ui(ui);
  }
  if (o.command == "web") {
    web::WebOptions web;
    web.config = cl.path;
    web.repo = repo->name;
    web.artifacts = o.artifacts;
    if (!o.listen.empty()) web.listen = o.listen;
    return web::run_web(web);
  }
  if (o.command == "scan") return cmd_scan(cl, o, *repo);
  if (o.command == "check") return cmd_check(cl, o, *repo, false);
  if (o.command == "release" || o.command == "publish") return cmd_release(cl, o, *repo);
  if (o.command == "verify") return cmd_verify(o, *repo);

  std::cerr << trf("cli.unknown_command", o.command) << "\n";
  std::cerr << tr("cli.help_hint") << "\n";
  return 2;
}
