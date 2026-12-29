#include "ui/app.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <iostream>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

#include <ftxui/component/component.hpp>
#include <ftxui/component/event.hpp>
#include <ftxui/component/screen_interactive.hpp>
#include <ftxui/dom/elements.hpp>
#include <ftxui/screen/terminal.hpp>

#include "apk.hpp"
#include "checks.hpp"
#include "config.hpp"
#include "diff.hpp"
#include "exec.hpp"
#include "i18n.hpp"
#include "publish.hpp"
#include "repo_state.hpp"
#include "scan.hpp"
#include "stage.hpp"
#include "yaml.hpp"

namespace frt {
namespace {

using namespace ftxui;

enum Tab { TabSources = 0, TabChecks, TabPreview, TabPreflight, TabPublish, TabRepo, TabCount };

const char* kTabKeys[] = {"ui.tab_sources", "ui.tab_checks", "ui.tab_preview",
                          "ui.tab_preflight", "ui.tab_publish", "ui.tab_repo"};

struct App {
  UiOptions opts;
  ConfigLoad cl;
  Repo* repo = nullptr;

  fs::path artifacts;
  std::vector<ApkInfo> apks;
  std::vector<AppSet> sets;
  std::vector<bool> selected;
  std::map<std::string, MetadataInfo> metadata;
  Selection current;

  RepoState state;
  FdroidConfig conf;
  std::vector<Issue> base_preflight;
  std::vector<Issue> issues;
  std::vector<Issue> preflight;
  DiffTree diff;

  int tab = TabSources;
  int cursor[TabCount] = {0, 0, 0, 0, 0, 0};
  int offset[TabCount] = {0, 0, 0, 0, 0, 0};

  bool show_unchanged = false;
  std::string detail = "normal";
  bool confirming = false;
  std::atomic<bool> publishing{false};
  std::atomic<bool> reload_after_publish{false};
  bool verified = false;
  bool verify_ok = false;

  std::mutex log_mu;
  std::string log_text;
  std::mutex status_mu;
  std::string status;
  ScreenInteractive* screen = nullptr;

  ~App() {
    UiState st;
    st.repo = repo ? repo->name : std::string{};
    st.tab = tab;
    st.show_unchanged = show_unchanged;
    save_state(st, default_state_path(), nullptr);
  }

  bool load(std::string* error) {
    cl = load_config(opts.config);
    if (!cl.exists) {
      *error = trf("err.no_config", cl.path.string());
      return false;
    }
    if (!cl.ok) {
      *error = trf("ui.config_error", cl.error);
      return false;
    }
    // The language was already resolved from --lang / [ui].language in main().
    std::string name = opts.repo.empty() ? cl.cfg.default_repo : opts.repo;
    if (name.empty() && !cl.cfg.repos.empty()) name = cl.cfg.repos.front().name;
    repo = find_repo(cl.cfg, name);
    if (repo == nullptr) {
      *error = trf("cli.repo_not_found", name);
      return false;
    }
    artifacts = opts.artifacts.empty() ? cl.cfg.artifacts : opts.artifacts;
    show_unchanged = cl.cfg.ui.show_unchanged;
    detail = cl.cfg.ui.detail;
    UiState st = load_state(default_state_path());
    if (st.repo == repo->name) {
      show_unchanged = st.show_unchanged;
      tab = std::clamp(st.tab, 0, static_cast<int>(TabCount) - 1);
    }
    return true;
  }

  void reload() {
    if (artifacts.empty()) {
      set_status(tr("cli.no_artifacts"));
      return;
    }
    set_status(tr("ui.scanning"));
    apks = scan_apks(artifacts, cl.cfg.scan_depth, true);
    sets = group_apks(apks);
    std::vector<std::string> ids;
    for (const auto& s : sets) ids.push_back(s.appid);
    metadata = load_metadata_for(*repo, ids);
    selected.assign(sets.size(), true);
    for (auto& c : cursor) c = 0;
    for (auto& o : offset) o = 0;
    state = load_repo_state(*repo);
    conf = load_fdroid_config(*repo);
    PreflightInput pi;
    pi.repo = *repo;
    pi.conf = conf;
    pi.apks = &apks;
    pi.policy = &cl.cfg.policy;
    base_preflight = run_preflight(pi);
    recompute();
    set_status(trf("ui.scan_done", apks.size(), sets.size()));
  }

  void refresh_repo_context() {
    std::vector<std::string> ids;
    for (const auto& s : sets) ids.push_back(s.appid);
    metadata = load_metadata_for(*repo, ids);
    state = load_repo_state(*repo);
    conf = load_fdroid_config(*repo);
    PreflightInput pi;
    pi.repo = *repo;
    pi.conf = conf;
    pi.apks = &apks;
    pi.policy = &cl.cfg.policy;
    base_preflight = run_preflight(pi);
  }

  void recompute() {
    current = select_apks(apks, sets, selected);
    CheckInput ci;
    ci.apks = &current.apks;
    ci.state = &state;
    ci.metadata = &metadata;
    ci.policy = &cl.cfg.policy;
    ci.repo_name = repo ? repo->name : std::string{};
    issues = run_checks(ci);
    preflight = base_preflight;

    DiffInput di;
    di.apks = &current.apks;
    di.state = &state;
    di.metadata = &metadata;
    di.repo_name = repo ? repo->name : std::string{};
    di.create_metadata = cl.cfg.policy.create_metadata;
    diff = build_diff(di);
  }

  int block_count() const {
    return count_issues(issues, Severity::Block) + count_issues(preflight, Severity::Block);
  }
  int warn_count() const {
    return count_issues(issues, Severity::Warn) + count_issues(preflight, Severity::Warn);
  }
  int selected_apks() const { return static_cast<int>(current.apks.size()); }

  void toggle(int index) {
    if (index < 0 || index >= static_cast<int>(selected.size())) return;
    selected[index] = !selected[index];
    recompute();
  }

  void toggle_all(bool value) {
    for (std::size_t i = 0; i < selected.size(); ++i) selected[i] = value;
    recompute();
  }

  void append_log(const std::string& text) {
    std::lock_guard<std::mutex> lock(log_mu);
    log_text += text;
    if (log_text.size() > 512 * 1024) log_text.erase(0, log_text.size() - 512 * 1024);
  }

  void set_status(const std::string& text) {
    std::lock_guard<std::mutex> lock(status_mu);
    status = text;
  }

  std::string get_status() {
    std::lock_guard<std::mutex> lock(status_mu);
    return status;
  }

  void start_publish();
};

std::string severity_tag(Severity s) {
  switch (s) {
    case Severity::Block: return tr("web.sev_block");
    case Severity::Warn: return tr("web.sev_warn");
    default: return tr("web.sev_ok");
  }
}

Color severity_color(Severity s) {
  switch (s) {
    case Severity::Block: return Color::Red;
    case Severity::Warn: return Color::Yellow;
    default: return Color::Green;
  }
}

Element tab_label(int index, const App& app) {
  Element e = text(tr(kTabKeys[index]));
  if (app.tab == index) return e | bold | inverted;
  return e | dim;
}

Element header(App& a) {
  std::string repo_line = a.repo ? a.repo->name + "  " + a.repo->base.string() : tr("ui.no_repo");
  auto left = hbox({text(tr("app.title")) | bold, text("  "), text(repo_line) | dim});
  auto right = text(language_code()) | dim;
  return hbox({left, filler(), right}) | border;
}

Element issues_panel(const std::vector<Issue>& issues, int& cursor, int& offset, int height) {
  std::vector<Element> rows;
  const int total = static_cast<int>(issues.size());
  if (total == 0) return vbox({text(tr("common.none")) | dim}) | flex;
  if (height <= 0) height = 1;
  auto line_count = [](const Issue& is) {
    int n = 1;
    if (!is.detail.empty() && is.detail != is.msg) ++n;
    if (!issue_suggestion(is).empty()) ++n;
    return n;
  };
  cursor = std::clamp(cursor, 0, total - 1);
  if (cursor < offset) offset = cursor;
  if (offset < 0) offset = 0;
  // Keep the cursor issue in view even when issues show detail/suggestion
  // lines (each issue may occupy more than one terminal row).
  int cursor_lines = 0;
  for (int i = offset; i <= cursor; ++i) cursor_lines += line_count(issues[i]);
  while (offset < cursor && cursor_lines > height) {
    cursor_lines -= line_count(issues[offset]);
    ++offset;
  }
  int used = 0;
  for (int i = offset; i < total; ++i) {
    const Issue& is = issues[i];
    const int n = line_count(is);
    if (used + n > height) break;
    std::string tag = "[" + severity_tag(is.sev) + "]";
    Element line = hbox({text(tag) | color(severity_color(is.sev)), text(" "), text(is.msg)});
    if (!is.detail.empty() && is.detail != is.msg) {
      line = vbox({line, text("      " + is.detail) | dim});
    }
    const std::string hint = issue_suggestion(is);
    if (!hint.empty()) {
      Element hint_line = text("      " + trf("issue.suggestion", hint)) | color(Color::Cyan);
      line = vbox({line, hint_line});
    }
    if (i == cursor) line = line | inverted;
    rows.push_back(line);
    used += n;
  }
  return vbox(std::move(rows)) | flex;
}

Element sources_panel(App& a, int height) {
  std::vector<Element> rows;
  if (a.sets.empty()) {
    return vbox({text(trf("sources.empty", a.artifacts.string())) | dim}) | flex;
  }
  const int total = static_cast<int>(a.sets.size());
  int& cursor = a.cursor[TabSources];
  int& offset = a.offset[TabSources];
  cursor = std::clamp(cursor, 0, total - 1);
  if (cursor < offset) offset = cursor;
  if (height > 0 && cursor >= offset + height) offset = cursor - height + 1;
  if (offset < 0) offset = 0;

  for (int i = offset; i < total && static_cast<int>(rows.size()) < height; ++i) {
    const AppSet& s = a.sets[i];
    const ApkInfo& first = a.apks[s.apks.front()];
    bool checked = i < static_cast<int>(a.selected.size()) && a.selected[i];
    SetStatus status = compare_with_repo(s, a.apks, a.state);
    std::string mark = checked ? "[x] " : "[ ] ";
    std::string sign = first.signature_ok ? short_fingerprint(first.signer) : tr("sources.no_signer");
    auto meta_it = a.metadata.find(s.appid);
    bool meta_ok = meta_it != a.metadata.end() && meta_it->second.exists;
    std::string line = mark + s.appid + "  " +
                       (s.newest_version_name.empty() ? "?" : s.newest_version_name) + " (" +
                       std::to_string(s.newest_version_code) + ")  " +
                       tr(set_status_key(status)) + "  " + sign + "  " +
                       (meta_ok ? tr("sources.meta_ok") : tr("sources.meta_missing"));
    Element row = text(line);
    if (!checked) row = row | dim;
    if (!first.error.empty()) row = row | color(Color::Red);
    if (status == SetStatus::Downgrade) row = row | color(Color::Red);
    if (i == cursor) row = row | inverted;
    rows.push_back(row);
  }
  if (total > height && static_cast<int>(rows.size()) >= height) {
    rows.push_back(text(trf("common.items", total)) | dim);
  }
  return vbox(std::move(rows)) | flex;
}

Element preview_panel(App& a, int height) {
  FoldPolicy fp;
  fp.show_unchanged = a.show_unchanged;
  fp.unchanged_fold = a.cl.cfg.ui.unchanged_fold;
  fp.detail = a.detail;
  auto lines = render_diff_text(a.diff, fp);
  if (lines.empty()) return vbox({text(tr("diff.empty")) | dim}) | flex;
  const int total = static_cast<int>(lines.size());
  int& offset = a.offset[TabPreview];
  offset = std::clamp(offset, 0, std::max(0, total - 1));
  std::vector<Element> rows;
  for (int i = offset; i < total && static_cast<int>(rows.size()) < height; ++i) {
    rows.push_back(text(lines[i]));
  }
  return vbox(std::move(rows)) | flex;
}

Element repo_panel(App& a, int height) {
  if (!a.state.exists) return vbox({text(tr("ui.repo_empty")) | dim}) | flex;
  std::vector<Element> rows;
  const int total = static_cast<int>(a.state.apps.size());
  int& cursor = a.cursor[TabRepo];
  int& offset = a.offset[TabRepo];
  cursor = std::clamp(cursor, 0, std::max(0, total - 1));
  if (cursor < offset) offset = cursor;
  if (height > 0 && cursor >= offset + height) offset = cursor - height + 1;
  if (offset < 0) offset = 0;
  auto it = a.state.apps.begin();
  std::advance(it, std::min(offset, std::max(0, total - 1)));
  for (int i = offset; i < total && static_cast<int>(rows.size()) < height; ++i, ++it) {
    const PublishedApp& app = it->second;
    long long latest = 0;
    std::string vname;
    for (const auto& [vc, v] : app.versions) {
      if (vc > latest) {
        latest = vc;
        vname = v.version_name;
      }
    }
    std::string line = app.appid + "  " + trf("ui.repo_latest", latest) + "  " + vname + "  " +
                       trf("ui.repo_versions", app.versions.size());
    Element row = text(line);
    if (i == cursor) row = row | inverted;
    rows.push_back(row);
  }
  return vbox(std::move(rows)) | flex;
}

Element publish_panel(App& a, int height) {
  std::vector<Element> lines;
  if (a.publishing) {
    lines.push_back(text(tr("publish.running")) | color(Color::Yellow));
  } else if (a.verified) {
    lines.push_back(text(a.verify_ok ? tr("ui.verify_ok") : tr("ui.verify_failed")) |
                    color(a.verify_ok ? Color::Green : Color::Red) | bold);
  }
  if (a.block_count() > 0) lines.push_back(text(tr("ui.need_fix")) | color(Color::Red));
  lines.push_back(text(trf("publish.confirm", a.selected_apks(),
                           a.repo ? a.repo->name : std::string{})) |
                  bold);
  lines.push_back(text(tr("publish.full_repo_note")) | dim);
  lines.push_back(separator());

  std::string log;
  {
    std::lock_guard<std::mutex> lock(a.log_mu);
    log = a.log_text;
  }
  if (log.empty()) {
    lines.push_back(text(tr("ui.empty_log")) | dim);
  } else {
    std::vector<std::string> all;
    std::stringstream ss(log);
    std::string line;
    while (std::getline(ss, line)) all.push_back(line);
    int keep = std::max(1, height - static_cast<int>(lines.size()));
    int start = std::max(0, static_cast<int>(all.size()) - keep);
    for (int i = start; i < static_cast<int>(all.size()); ++i) lines.push_back(text(all[i]));
  }
  return vbox(std::move(lines)) | flex;
}

Element body(App& a) {
  const int h = std::max(5, Terminal::Size().dimy - 13);
  switch (a.tab) {
    case TabSources: {
      std::vector<Element> lines;
      lines.push_back(text(trf("sources.dir", a.artifacts.string())) | dim);
      lines.push_back(text(trf("sources.selected", a.selected_apks(), a.sets.size())) | dim);
      lines.push_back(separator());
      lines.push_back(sources_panel(a, std::max(1, h - 3)));
      return vbox(std::move(lines)) | flex;
    }
    case TabChecks:
      return issues_panel(a.issues, a.cursor[TabChecks], a.offset[TabChecks], h);
    case TabPreview: {
      std::vector<Element> lines;
      lines.push_back(text(trf("diff.summary", a.diff.added, a.diff.modified, a.diff.unchanged)) |
                      bold);
      if (!a.show_unchanged) lines.push_back(text(tr("diff.unchanged_hidden")) | dim);
      lines.push_back(separator());
      lines.push_back(preview_panel(a, std::max(1, h - 2)));
      return vbox(std::move(lines)) | flex;
    }
    case TabPreflight:
      return issues_panel(a.preflight, a.cursor[TabPreflight], a.offset[TabPreflight], h);
    case TabPublish:
      return publish_panel(a, h);
    case TabRepo:
      return repo_panel(a, h);
    default:
      return text("") | flex;
  }
}

std::string footer_hint(const App& a) {
  switch (a.tab) {
    case TabSources:
      return std::string(tr("ui.select")) + "   " + tr("ui.reload") + "   " + tr("ui.release") +
             "   " + tr("ui.tabs");
    case TabPreview:
      return std::string(tr("ui.toggle_unchanged")) + "   " + tr("ui.detail") + "   " +
             tr("ui.scroll") + "   " + tr("ui.tabs");
    default:
      return std::string(tr("ui.scroll")) + "   " + tr("ui.tabs") + "   " + tr("ui.quit");
  }
}

Element footer(App& a) {
  std::string right = a.get_status();
  std::string counts = trf("ui.issues_count", a.block_count() + a.warn_count());
  return hbox({text(footer_hint(a)) | dim, filler(), text(counts + "  " + right) | dim}) |
         border;
}

Element dialog(App& a) {
  std::vector<Element> lines;
  lines.push_back(text(tr("ui.confirm_title")) | bold);
  lines.push_back(separator());
  lines.push_back(text(trf("ui.confirm_body", a.selected_apks(),
                           a.repo ? a.repo->name : std::string{})));
  lines.push_back(text(tr("publish.full_repo_note")) | dim);
  if (a.block_count() > 0) {
    lines.push_back(text(tr("ui.need_fix")) | color(Color::Red));
    lines.push_back(text(tr("ui.need_fix_detail")) | dim);
  } else {
    PlanInput pi;
    pi.repo = *a.repo;
    pi.apks = &a.current.apks;
    pi.state = &a.state;
    pi.metadata = &a.metadata;
    pi.policy = &a.cl.cfg.policy;
    pi.update = &a.cl.cfg.update;
    PublishPlan plan = build_plan(pi);
    if (plan.needs_replace) {
      lines.push_back(text(tr("publish.confirm_replace")) | color(Color::Yellow));
    }
    if (plan.signs_unsigned) {
      lines.push_back(text(trf("publish.signs_unsigned", plan.unsigned_count)) |
                      color(Color::Yellow));
    }
    for (const auto& cp : plan.copies) {
      lines.push_back(text("cp  " + cp.src.string() + " -> " + cp.dst.string()) | dim);
    }
    for (const auto& id : plan.create_metadata) {
      lines.push_back(text(trf("publish.meta_plan", id, metadata_path(*a.repo, id).string())) |
                      dim);
    }
    for (const auto& op : plan.icons) {
      lines.push_back(text(trf("publish.icon_plan", op.appid, op.src.filename().string(),
                               op.dst.string())) |
                      dim);
    }
    for (const auto& p : plan.removals) {
      lines.push_back(text("rm  " + p.string() + " (duplicate)") | dim);
    }
    for (const auto& c : plan.commands) {
      lines.push_back(text("$ " + (c.display.empty() ? display_argv(c.argv) : c.display)) | dim);
    }
    if (!plan.ok) lines.push_back(text(plan.error) | color(Color::Red));
  }
  lines.push_back(separator());
  lines.push_back(text(tr("ui.confirm_hint")) | dim);
  return vbox(std::move(lines)) | border | bgcolor(Color::Black) | center;
}

void App::start_publish() {
  confirming = false;
  if (block_count() > 0) {
    set_status(tr("ui.need_fix"));
    return;
  }
  StageResult staged = stage_apks(current.apks);
  if (!staged.ok) {
    set_status(staged.error);
    return;
  }

  PlanInput pi;
  pi.repo = *repo;
  pi.apks = &staged.apks;
  pi.state = &state;
  pi.metadata = &metadata;
  pi.policy = &cl.cfg.policy;
  pi.update = &cl.cfg.update;
  PublishPlan plan = build_plan(pi);
  if (!plan.ok) {
    set_status(plan.error);
    cleanup_stage(staged.dir);
    return;
  }

  {
    std::lock_guard<std::mutex> lock(log_mu);
    log_text.clear();
  }
  append_log("  " + tr("publish.full_repo_note") + "\n");
  for (const auto& cp : plan.copies) {
    append_log("  cp  " + cp.src.string() + " -> " + cp.dst.string() + "\n");
  }
  if (plan.signs_unsigned) {
    append_log("  !   " + trf("publish.signs_unsigned", plan.unsigned_count) + "\n");
  }
  if (plan.needs_replace) append_log("  ! " + tr("publish.confirm_replace") + "\n");
  for (const auto& id : plan.create_metadata) {
    append_log("  " + trf("publish.meta_plan", id, metadata_path(*repo, id).string()) + "\n");
  }
  for (const auto& op : plan.icons) {
    append_log("  " + trf("publish.icon_plan", op.appid, op.src.filename().string(),
                          op.dst.string()) +
               "\n");
  }
  for (const auto& p : plan.removals) {
    append_log("  rm  " + p.string() + " (duplicate)\n");
  }
  for (const auto& c : plan.commands) {
    append_log("$ " + (c.display.empty() ? display_argv(c.argv) : c.display) + "\n");
  }
  publishing = true;
  verified = false;
  tab = TabPublish;
  set_status(trf("ui.publish_start", current.apks.size()));

  auto apks_copy = staged.apks;
  fs::path stage_dir = staged.dir;
  Repo repo_copy = *repo;
  FdroidConfig conf_copy = conf;
  long long previous = state.timestamp;
  App* self = this;
  ScreenInteractive* scr = screen;

  std::thread([self, plan, apks_copy, repo_copy, conf_copy, previous, scr,
               stage_dir]() mutable {
    auto sink = [self](std::string_view s) { self->append_log(std::string(s)); };
    ExecResult er = execute_plan(
        plan, apks_copy, repo_copy, conf_copy, sink,
        [&]() { return verify_publish(repo_copy, apks_copy, conf_copy, previous); });
    for (const auto& i : er.verify) {
      if (i.sev == Severity::Ok) continue;
      self->append_log("[" + severity_tag(i.sev) + "] " + i.msg + "\n");
    }
    bool ok = er.all_ok;
    std::string message;
    if (!ok) {
      message = trf("ui.publish_failed", er.error);
      self->append_log("\n" + message + "\n");
      if (er.rolled_back) self->append_log(tr("publish.rolled_back") + "\n");
    } else {
      message = tr("ui.verify_ok");
      self->append_log("\n" + message + "\n");
    }
    self->verified = true;
    self->verify_ok = ok;
    cleanup_stage(stage_dir);
    self->publishing = false;
    self->reload_after_publish = true;
    self->set_status(message);
    if (scr) scr->PostEvent(Event::Custom);
  }).detach();
}

int tab_total(App& a, int tab) {
  switch (tab) {
    case TabSources: return static_cast<int>(a.sets.size());
    case TabChecks: return static_cast<int>(a.issues.size());
    case TabPreflight: return static_cast<int>(a.preflight.size());
    case TabRepo: return static_cast<int>(a.state.apps.size());
    case TabPreview: {
      FoldPolicy fp;
      fp.show_unchanged = a.show_unchanged;
      fp.unchanged_fold = a.cl.cfg.ui.unchanged_fold;
      fp.detail = a.detail;
      return static_cast<int>(render_diff_text(a.diff, fp).size());
    }
    default: return 0;
  }
}

bool handle_event(App& a, const Event& e) {
  if (e == Event::Custom) {
    if (a.reload_after_publish.exchange(false)) {
      a.refresh_repo_context();
    }
    a.recompute();
    return true;
  }
  if (a.publishing) return true;
  if (a.confirming) {
    if (e == Event::Character('y') || e == Event::Character('Y') || e == Event::Return) {
      if (a.block_count() == 0) a.start_publish();
      else a.confirming = false;
      return true;
    }
    if (e == Event::Escape || e == Event::Character('n') || e == Event::Character('N')) {
      a.confirming = false;
      return true;
    }
    return true;
  }

  if (e == Event::Character('q') ||
      (e.is_character() && !e.character().empty() && e.character()[0] == 3)) {
    if (a.screen) a.screen->Exit();
    return true;
  }
  if (e == Event::Tab) {
    a.tab = (a.tab + 1) % TabCount;
  } else if (e == Event::TabReverse) {
    a.tab = (a.tab + TabCount - 1) % TabCount;
  } else if (e.is_character() && e.character().size() == 1 && e.character()[0] >= '1' &&
             e.character()[0] <= '6') {
    a.tab = e.character()[0] - '1';
  } else if (e == Event::Character('l')) {
    std::vector<std::string> langs;
    for (const std::string& code : supported_languages()) {
      if (code != "auto") langs.push_back(code);
    }
    if (!langs.empty()) {
      auto it = std::find(langs.begin(), langs.end(), language_code());
      std::size_t next = it == langs.end() ? 0 : static_cast<std::size_t>(it - langs.begin() + 1);
      if (next >= langs.size()) next = 0;
      set_language_setting(langs[next]);
    }
  } else if (e == Event::Character('r')) {
    if (a.tab == TabSources) a.reload();
  } else if (e == Event::Character(' ')) {
    if (a.tab == TabSources) a.toggle(a.cursor[TabSources]);
  } else if (e == Event::Character('a')) {
    if (a.tab == TabSources) a.toggle_all(true);
  } else if (e == Event::Character('n')) {
    if (a.tab == TabSources) a.toggle_all(false);
  } else if (e == Event::Character('u')) {
    a.show_unchanged = !a.show_unchanged;
    a.offset[TabPreview] = 0;
  } else if (e == Event::Character('d')) {
    a.detail = a.detail == "summary" ? "normal" : (a.detail == "normal" ? "full" : "summary");
    a.offset[TabPreview] = 0;
    a.recompute();
  } else if (e == Event::Return) {
    if (a.selected_apks() == 0) a.set_status(tr("ui.no_selection"));
    else a.confirming = true;
  } else if (e == Event::ArrowUp || e == Event::Character('k') || e == Event::ArrowDown ||
             e == Event::Character('j') || e == Event::PageUp || e == Event::PageDown) {
    int delta = 0;
    if (e == Event::ArrowUp || e == Event::Character('k')) delta = -1;
    if (e == Event::ArrowDown || e == Event::Character('j')) delta = 1;
    if (e == Event::PageUp) delta = -10;
    if (e == Event::PageDown) delta = 10;
    if (a.tab == TabPreview) {
      int total = tab_total(a, TabPreview);
      a.offset[TabPreview] = std::clamp(a.offset[TabPreview] + delta, 0, std::max(0, total - 1));
    } else {
      int total = tab_total(a, a.tab);
      if (total > 0) {
        int& c = a.cursor[a.tab];
        c = std::clamp(c + delta, 0, total - 1);
      }
    }
  } else {
    return false;
  }
  return true;
}

}  // namespace

int run_ui(const UiOptions& opts) {
  App app;
  app.opts = opts;
  auto screen = ScreenInteractive::Fullscreen();
  app.screen = &screen;
  std::string error;
  if (!app.load(&error)) {
    std::cerr << error << "\n";
    return 2;
  }
  app.reload();

  auto renderer = Renderer([&] {
    std::vector<Element> tabs;
    for (int i = 0; i < TabCount; ++i) {
      tabs.push_back(tab_label(i, app));
      if (i + 1 < TabCount) tabs.push_back(text("  "));
    }
    Element base =
        vbox({header(app), hbox(std::move(tabs)) | border, body(app), footer(app)}) | flex;
    if (app.confirming) return dbox({base, dialog(app)});
    return base;
  });
  auto component = renderer | CatchEvent([&](const Event& e) { return handle_event(app, e); });

  screen.Loop(component);
  return 0;
}

}  // namespace frt
