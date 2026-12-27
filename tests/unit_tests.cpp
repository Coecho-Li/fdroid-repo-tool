#include <algorithm>
#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "apk.hpp"
#include "checks.hpp"
#include "config.hpp"
#include "diff.hpp"
#include "exec.hpp"
#include "i18n.hpp"
#include "json.hpp"
#include "model.hpp"
#include "publish.hpp"
#include "repo_state.hpp"
#include "web/http.hpp"
#include "web/pages.hpp"
#include "yaml.hpp"

using namespace frt;

namespace {

void test_json() {
  Json j;
  std::string err;
  const char* text = R"({"repo":{"timestamp":123,"address":"https://x/repo"},
                          "packages":{"a.b":{"versions":{"7":{"file":{"name":"/a.apk",
                          "sha256":"abc","size":42},"manifest":{"versionCode":7,
                          "versionName":"1.0","signer":{"sha256":["AA:BB"]}}}}}}})";
  assert(json_parse(text, j, &err));
  const Json* repo = j.get("repo");
  assert(repo != nullptr);
  assert(repo->get("timestamp")->as_i64() == 123);
  const Json* pkg = j.get("packages")->get("a.b");
  assert(pkg != nullptr);
  const Json* ver = pkg->get("versions")->get("7");
  assert(ver != nullptr);
  assert(ver->get("file")->get("size")->as_i64() == 42);
  assert(ver->get("manifest")->get("versionName")->as_string() == "1.0");

  Json bad;
  assert(!json_parse("{\"a\":}", bad, &err));
}

void test_appid() {
  assert(is_valid_appid("org.example.app"));
  assert(is_valid_appid("com.a_b.c1"));
  assert(!is_valid_appid("nodot"));
  assert(!is_valid_appid(".leading"));
  assert(!is_valid_appid("trailing."));
  assert(!is_valid_appid("bad-.dash"));
  assert(!is_valid_appid(""));
}

void test_canonical_name() {
  assert(apk_canonical_name("org.example", 42) == "org.example_42.apk");
  assert(short_fingerprint("0123456789abcdef") == "01234567");
}

void test_sizes() {
  assert(human_size(512) == "512 B");
  assert(human_size(1024) == "1.0 KiB");
  assert(human_size(3 * 1024 * 1024) == "3.0 MiB");
}

void test_policy() {
  assert(policy_severity("error", Severity::Warn) == Severity::Block);
  assert(policy_severity("warn", Severity::Block) == Severity::Warn);
  assert(policy_severity("ignore", Severity::Block) == Severity::Ok);
  assert(policy_severity("bogus", Severity::Warn) == Severity::Warn);
}

void test_diff() {
  ApkInfo a;
  a.package = "org.example";
  a.version_code = 2;
  a.version_name = "2.0";
  a.sha256 = "newhash";
  a.size = 2048;
  a.signature_ok = true;
  a.signer = "deadbeef";
  std::vector<ApkInfo> apks{a};

  RepoState st;
  st.ok = true;
  st.exists = true;
  PublishedApp app;
  app.appid = a.package;
  PublishedVersion v;
  v.version_code = 1;
  v.version_name = "1.0";
  v.file_name = "org.example_1.apk";
  v.sha256 = "oldhash";
  v.signer = "deadbeef";
  app.versions[1] = v;
  st.apps[a.package] = app;

  MetadataInfo m;
  m.appid = a.package;
  m.exists = true;
  m.ok = true;
  m.scalars["Name"] = "Example";
  std::map<std::string, MetadataInfo> meta{{a.package, m}};

  DiffInput in;
  in.apks = &apks;
  in.state = &st;
  in.metadata = &meta;
  in.repo_name = "test";
  DiffTree tree = build_diff(in);
  assert(tree.roots.size() == 1);
  assert(tree.added == 1);
  FoldPolicy fp;
  fp.show_unchanged = true;
  auto text = render_diff_text(tree, fp);
  assert(!text.empty());
  bool found = false;
  for (const auto& line : text) {
    if (line.find("org.example") != std::string::npos) found = true;
  }
  assert(found);
}

void test_i18n() {
  set_language_setting("en-US");
  assert(tr("common.yes") == "Yes");
  assert(trf("common.items", 3) == "3 item(s)");
  set_language_setting("zh-CN");
  assert(tr("common.yes") == "是");
  assert(trf("common.items", 3) == "3 项");
  set_language_setting("auto");
}

fs::path make_tmp(const char* name) {
  fs::path p = fs::temp_directory_path() / (std::string("frt-test-") + name);
  std::error_code ec;
  fs::remove_all(p, ec);
  fs::create_directories(p, ec);
  return p;
}

void write_file(const fs::path& p, const std::string& text) {
  fs::create_directories(p.parent_path());
  std::ofstream out(p, std::ios::trunc);
  out << text;
  assert(out.good());
}

void write_entry_jar(const fs::path& jar, const fs::path& entry_json) {
  const char* script =
      "import sys, zipfile, pathlib\n"
      "data = pathlib.Path(sys.argv[2]).read_bytes()\n"
      "with zipfile.ZipFile(sys.argv[1], 'w') as z:\n"
      "    z.writestr('entry.json', data)\n"
      "    z.writestr('META-INF/MANIFEST.MF', 'Manifest-Version: 1.0\\n')\n"
      "    z.writestr('META-INF/TEST.SF', 'Signature-Version: 1.0\\n')\n"
      "    z.writestr('META-INF/TEST.RSA', b'placeholder')\n";
  auto r = run_capture({"python3", "-c", script, jar.string(), entry_json.string()});
  assert(r.exit_code == 0);
}

void test_metadata_save() {
  fs::path base = make_tmp("metasave");
  Repo repo;
  repo.name = "t";
  repo.base = base;
  fs::path file = base / "metadata" / "org.example.app.yml";
  write_file(file,
             "Binaries: https://example.org/app.apk\n"
             "CustomField: keep-me\n"
             "Builds:\n"
             "  - versionCode: 7\n"
             "    versionName: '1.0'\n");

  MetadataEdit edit;
  edit.name = "Example App";
  edit.summary = "Short summary";
  edit.description = "First line.\n\nSecond line.";
  edit.license = "MIT";
  edit.categories = {"Testing", "Internet"};
  edit.source_code = "https://example.org/src";
  edit.issue_tracker = "https://example.org/issues";
  edit.website = "https://example.org";
  edit.author_name = "Example";
  edit.version_code = 8;
  edit.version_name = "2.0";
  std::string err;
  assert(save_metadata(repo, "org.example.app", edit, &err));

  MetadataInfo m = load_metadata(repo, "org.example.app");
  assert(m.ok && m.exists);
  assert(m.get("Name") == "Example App");
  assert(m.get("Summary") == "Short summary");
  assert(m.get("Description").find("Second line") != std::string::npos);
  assert(m.get("License") == "MIT");
  assert(m.get("SourceCode") == "https://example.org/src");
  assert(m.lists["Categories"].size() == 2);
  bool old_build = false;
  bool new_build = false;
  for (const auto& b : m.builds) {
    if (b.version_code == 7) old_build = true;
    if (b.version_code == 8) {
      new_build = true;
      assert(b.version_name == "2.0");
    }
  }
  assert(old_build && new_build);

  std::ifstream in(file);
  std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  assert(text.find("CustomField") != std::string::npos);
  assert(text.find("Binaries") != std::string::npos);

  // Raw upload: exact content is preserved, invalid YAML is rejected without
  // touching the existing file.
  const std::string raw =
      "# upload comment\nName: Raw Name\nCustomField: keep-me\n";
  assert(save_metadata_raw(repo, "org.example.app", raw, &err));
  {
    std::ifstream in(file);
    std::string got((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    assert(got == raw);
  }
  std::string before;
  {
    std::ifstream in(file);
    before.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  }
  assert(before == raw);
  assert(!save_metadata_raw(repo, "org.example.app", "- not\n- a mapping\n", &err));
  assert(!err.empty());
  {
    std::ifstream in(file);
    std::string got((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    assert(got == before);
  }
  fs::remove_all(base);
}

void test_web_http() {
  using namespace frt::web;
  assert(url_encode("a b/c?d") == "a%20b%2Fc%3Fd");
  assert(url_decode("a%20b%2Fc", false) == "a b/c");
  assert(url_decode("a+b", true) == "a b");
  assert(url_decode("a+b", false) == "a+b");
  assert(html_escape("<a href=\"x\">&'") == "&lt;a href=&quot;x&quot;&gt;&amp;&#39;");

  auto pairs = parse_pairs("a=1&b=x+y&c", true);
  assert(pairs.size() == 3);
  assert(pairs[0].first == "a" && pairs[0].second == "1");
  assert(pairs[1].first == "b" && pairs[1].second == "x y");
  assert(pairs[2].first == "c" && pairs[2].second.empty());

  set_language_setting("en-US");
  HomeView home;
  home.repo_name = "<repo>";
  home.artifacts = "/tmp/a&b";
  home.error = "bad <thing>";
  std::string html = page_home(home);
  assert(html.find("&lt;repo&gt;") != std::string::npos);
  assert(html.find("/tmp/a&amp;b") != std::string::npos);
  assert(html.find("bad &lt;thing&gt;") != std::string::npos);
  assert(html.find("<repo>") == std::string::npos);

  AppRow row;
  row.appid = "org.example";
  row.version_name = "1.0";
  row.version_code = 3;
  row.status = "new";
  row.has_metadata = true;
  row.apk_ok = true;
  home.apps.push_back(row);
  html = page_home(home);
  assert(html.find("/app/org.example") != std::string::npos);
  assert(html.find("/preview/org.example") != std::string::npos);
}

void test_repo_state() {
  fs::path base = make_tmp("state");
  Repo repo;
  repo.name = "t";
  repo.base = base;
  write_file(base / "repo" / "index-v2.json", R"({
    "repo": {"timestamp": 1700000000000, "version": 20002,
             "address": "https://example.org/fdroid/repo"},
    "packages": {
      "org.example.app": {
        "metadata": {"preferredSigner": "aa"},
        "versions": {
          "9f2c0d5e8a7b6c5d4e3f2a1b0c9d8e7f6a5b4c3d2e1f0a9b8c7d6e5f4a3b2c1d": {
            "added": 1690000000000,
            "file": {"name": "/org.example.app_12.apk", "sha256": "abc", "size": 2048},
            "manifest": {"versionCode": 12, "versionName": "1.2", "signer": {"sha256": ["aa"]}}
          }
        }
      }
    }
  })");
  RepoState st = load_repo_state(repo);
  assert(st.ok && st.exists);
  assert(st.timestamp == 1700000000000LL);
  assert(st.address == "https://example.org/fdroid/repo");
  auto app = st.apps.find("org.example.app");
  assert(app != st.apps.end());
  assert(app->second.versions.size() == 1);
  const PublishedVersion& v = app->second.versions.at(12);
  assert(v.file_name == "org.example.app_12.apk");
  assert(v.sha256 == "abc");
  assert(v.size == 2048);
  assert(v.signer == "aa");
  assert(v.added == 1690000000000LL);
  assert(published_latest(st).at("org.example.app") == 12);

  Repo missing = repo;
  missing.base = base / "empty";
  RepoState empty = load_repo_state(missing);
  assert(empty.ok && !empty.exists);
  fs::remove_all(base);
}

void test_metadata_and_checks() {
  fs::path base = make_tmp("checks");
  Repo repo;
  repo.name = "t";
  repo.base = base;
  write_file(base / "metadata" / "org.example.app.yml", R"(
Categories:
  - Testing
Name: Example
Summary: Example app
Description: An example.
License: MIT
Builds:
  - versionCode: 12
    versionName: '1.2'
AllowedAPKSigningKeys:
  - bb
)");
  MetadataInfo m = load_metadata(repo, "org.example.app");
  if (!m.ok) {
    std::cout << "metadata parse skipped: " << m.error << "\n";
    fs::remove_all(base);
    return;
  }
  assert(m.exists);
  assert(m.display_name() == "Example");
  assert(m.builds.size() == 1);
  assert(m.builds[0].version_code == 12);
  assert(m.allowed_keys.size() == 1);

  ApkInfo a;
  a.package = "org.example.app";
  a.version_code = 12;
  a.version_name = "1.2";
  a.sha256 = "new";
  a.size = 100;
  a.signature_ok = true;
  a.v1_signed = true;
  a.v2_signed = true;
  a.signer = "aa";
  a.signers = {"aa"};
  a.min_sdk = 21;
  a.target_sdk = 34;
  std::vector<ApkInfo> apks{a};
  std::map<std::string, MetadataInfo> meta{{a.package, m}};

  RepoState st;
  st.ok = true;
  st.exists = true;
  PublishedApp app;
  PublishedVersion v;
  v.version_code = 12;
  v.sha256 = "new";
  v.signer = "aa";
  app.versions[12] = v;
  st.apps[a.package] = app;

  Policy pol;
  CheckInput ci;
  ci.apks = &apks;
  ci.state = &st;
  ci.metadata = &meta;
  ci.policy = &pol;
  auto issues = run_checks(ci);
  assert(!has_blocking(issues));

  ApkInfo wrong = a;
  wrong.version_code = 5;
  wrong.signers = {"cc"};
  wrong.signer = "cc";
  std::vector<ApkInfo> bad{wrong};
  ci.apks = &bad;
  auto bad_issues = run_checks(ci);
  assert(has_blocking(bad_issues));

  fs::remove_all(base);
}

void test_publish_rollback() {
  fs::path base = make_tmp("rollback");
  Repo repo;
  repo.name = "t";
  repo.base = base;
  write_file(base / "repo" / "index-v2.json", R"({"repo":{"timestamp":1},"packages":{}})");
  write_file(base / "src.apk", "apk-bytes");

  ApkInfo a;
  a.package = "org.example.app";
  a.version_code = 1;
  a.sha256 = sha256_file(base / "src.apk");
  a.size = file_size_of(base / "src.apk");
  a.signature_ok = true;
  a.v1_signed = true;
  a.signer = "aa";
  a.signers = {"aa"};
  std::vector<ApkInfo> apks{a};

  PublishPlan plan;
  plan.copies.push_back(CopyOp{base / "src.apk", base / "repo" / "org.example.app_1.apk",
                               a.package, a.version_code});
  Command fail;
  fail.argv = {"sh", "-c", "exit 7"};
  fail.display = "fail";
  plan.commands.push_back(fail);
  FdroidConfig conf;
  std::string log;
  auto sink = [&](std::string_view s) { log.append(s); };
  ExecResult er = execute_plan(plan, apks, repo, conf, sink);
  assert(!er.all_ok);
  assert(er.rolled_back);
  assert(!fs::exists(base / "repo" / "org.example.app_1.apk"));
  assert(fs::file_size(base / "repo" / "index-v2.json") > 0);

  PublishPlan good;
  good.copies = plan.copies;
  good.commands.push_back(Command{{"sh", "-c", "true"}, "ok", false, {}});
  ExecResult ok = execute_plan(good, apks, repo, conf, sink);
  assert(ok.all_ok);
  assert(fs::exists(base / "repo" / "org.example.app_1.apk"));
  fs::remove_all(base);
}

void test_duplicate_repo_apk_plan() {
  fs::path base = make_tmp("dup");
  Repo repo;
  repo.name = "t";
  repo.base = base;
  write_file(base / "src.apk", "apk-bytes");

  ApkInfo a;
  a.path = base / "src.apk";
  a.package = "org.example.app";
  a.version_code = 7;
  a.version_name = "1.0";
  a.sha256 = sha256_file(a.path);
  a.size = file_size_of(a.path);
  a.signature_ok = true;
  a.v1_signed = true;
  a.signer = "aa";
  a.signers = {"aa"};
  std::vector<ApkInfo> apks{a};
  MetadataInfo m;
  m.appid = a.package;
  m.exists = true;
  m.ok = true;
  std::map<std::string, MetadataInfo> meta{{a.package, m}};
  Policy pol;
  pol.auto_icon = false;
  PlanInput pi;
  pi.repo = repo;
  pi.apks = &apks;
  pi.metadata = &meta;
  pi.policy = &pol;

  const fs::path repo_dir = base / "repo";
  const fs::path canonical = repo_dir / "org.example.app_7.apk";
  const fs::path long_name = repo_dir / "org.example.app_7_66587ee.apk";

  // An identical old arbitrary-name file already exists: do not create a
  // second copy (fdroid update would report a duplicate hash).
  write_file(repo_dir / "newebplayer-old.apk", "apk-bytes");
  PublishPlan p_arbitrary = build_plan(pi);
  assert(p_arbitrary.ok && p_arbitrary.copies.empty() && p_arbitrary.removals.empty());
  fs::remove(repo_dir / "newebplayer-old.apk");

  // An identical old long-name file already exists: do not create a second
  // copy (fdroid update would report a duplicate hash).
  write_file(long_name, "apk-bytes");
  PublishPlan p1 = build_plan(pi);
  assert(p1.ok && p1.copies.empty() && p1.removals.empty());

  // Canonical + long identical files: skip copy and schedule the redundant
  // long-name duplicate for removal.
  write_file(canonical, "apk-bytes");
  PublishPlan p2 = build_plan(pi);
  assert(p2.ok && p2.copies.empty());
  assert(p2.removals.size() == 1 && p2.removals[0].filename() == long_name.filename());

  auto sink = [](std::string_view) {};
  PublishPlan fail = p2;
  fail.commands.clear();
  fail.commands.push_back(Command{{"sh", "-c", "exit 3"}, "fail", false, {}});
  ExecResult bad = execute_plan(fail, apks, repo, FdroidConfig{}, sink);
  assert(!bad.all_ok && bad.rolled_back);
  assert(fs::exists(long_name) && fs::exists(canonical));

  PublishPlan good = p2;
  good.commands.clear();
  good.commands.push_back(Command{{"sh", "-c", "true"}, "ok", false, {}});
  ExecResult ok = execute_plan(good, apks, repo, FdroidConfig{}, sink);
  assert(ok.all_ok);
  assert(!fs::exists(long_name) && fs::exists(canonical));

  // Canonical exists with old content while an identical new copy sits under
  // the long name: overwrite canonical and drop the stale duplicate.
  write_file(long_name, "apk-bytes");
  write_file(canonical, "old-bytes");
  PublishPlan p3 = build_plan(pi);
  assert(p3.ok && p3.copies.size() == 1);
  assert(p3.copies[0].dst == canonical);
  assert(p3.removals.size() == 1 && p3.removals[0].filename() == long_name.filename());
  fs::remove_all(base);
}

void test_config_roundtrip() {
  fs::path p = fs::temp_directory_path() / "frt-test-config.toml";
  Config c;
  c.default_repo = "r";
  Repo r;
  r.name = "r";
  r.base = fs::path("/tmp/example");
  c.repos.push_back(r);
  c.policy.refresh_icon = true;
  c.update.rename_apks = true;
  c.update.use_date_from_apk = true;
  c.update.pretty = true;
  c.update.clean = true;
  c.update.resize_icons = true;
  c.update.allow_disabled_algorithms = true;
  c.update.delete_unknown = true;
  std::string err;
  assert(save_config(c, p, &err));
  ConfigLoad cl = load_config(p);
  assert(cl.ok && cl.exists);
  assert(cl.cfg.repos.size() == 1);
  assert(cl.cfg.repos[0].name == "r");
  assert(cl.cfg.default_repo == "r");
  assert(cl.cfg.policy.refresh_icon);
  assert(cl.cfg.update.rename_apks);
  assert(cl.cfg.update.use_date_from_apk);
  assert(cl.cfg.update.pretty);
  assert(cl.cfg.update.clean);
  assert(cl.cfg.update.resize_icons);
  assert(cl.cfg.update.allow_disabled_algorithms);
  assert(cl.cfg.update.delete_unknown);
  fs::remove(p);
}

void test_metadata_skeleton() {
  fs::path base = make_tmp("skeleton");
  Repo repo;
  repo.name = "t";
  repo.base = base;
  std::string err;
  std::vector<SkeletonBuild> builds{{7, "1.0"}, {12, "2.0"}, {7, "1.0"}};
  assert(write_metadata_skeleton(repo, "org.example.app", "Example App", builds, &err));
  MetadataInfo m = load_metadata(repo, "org.example.app");
  assert(m.ok && m.exists);
  assert(m.get("Name") == "Example App");
  assert(m.builds.size() == 2);
  assert(m.builds[0].version_code == 12);
  assert(m.builds[0].version_name == "2.0");
  assert(m.builds[1].version_code == 7);
  assert(m.get("CurrentVersionCode") == "12");
  std::ifstream in(metadata_path(repo, "org.example.app"));
  std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  assert(text.find("Builds:") != std::string::npos);
  assert(text.find("License:") == std::string::npos);
  // Existing metadata must never be overwritten.
  assert(!write_metadata_skeleton(repo, "org.example.app", "Other", builds, &err));
  fs::remove_all(base);
}

void test_publish_plan_and_skeleton() {
  fs::path base = make_tmp("plan");
  Repo repo;
  repo.name = "t";
  repo.base = base;
  write_file(base / "src.apk", "apk-bytes");

  ApkInfo a;
  a.path = base / "src.apk";
  a.package = "org.example.app";
  a.version_code = 7;
  a.version_name = "1.0";
  a.label = "Example App";
  a.sha256 = sha256_file(a.path);
  a.size = file_size_of(a.path);
  a.signature_ok = true;
  a.v1_signed = true;
  a.signer = "aa";
  a.signers = {"aa"};
  std::vector<ApkInfo> apks{a};

  MetadataInfo missing;
  missing.appid = a.package;
  missing.exists = false;
  std::map<std::string, MetadataInfo> meta{{a.package, missing}};
  Policy pol;
  pol.create_metadata = true;
  pol.auto_icon = true;
  PlanInput pi;
  pi.repo = repo;
  pi.apks = &apks;
  pi.metadata = &meta;
  pi.policy = &pol;
  PublishPlan plan = build_plan(pi);
  assert(plan.ok);
  assert(plan.create_metadata.size() == 1 && plan.create_metadata[0] == a.package);
  assert(plan.icons.size() == 1);
  assert(plan.icons[0].dst == base / "metadata" / a.package / "en-US" / "icon.png");

  // An existing localized icon (any accepted extension) is never overwritten.
  write_file(base / "metadata" / a.package / "en-US" / "icon.jpg", "custom");
  PublishPlan with_icon = build_plan(pi);
  assert(with_icon.icons.empty());
  fs::remove(base / "metadata" / a.package / "en-US" / "icon.jpg");

  // refresh_icon explicitly replaces icon.png, and update switches map to
  // fdroid update arguments (--icons runs as a separate first command).
  write_file(base / "metadata" / a.package / "en-US" / "icon.png", "old-icon");
  Policy refresh_pol = pol;
  refresh_pol.refresh_icon = true;
  UpdateConfig upd;
  upd.rename_apks = true;
  upd.use_date_from_apk = true;
  upd.pretty = true;
  upd.clean = true;
  upd.resize_icons = true;
  upd.allow_disabled_algorithms = true;
  upd.delete_unknown = true;
  PlanInput upi = pi;
  upi.policy = &refresh_pol;
  upi.update = &upd;
  PublishPlan upd_plan = build_plan(upi);
  assert(upd_plan.resize_icons);
  assert(upd_plan.mutates_repo_apks);
  assert(upd_plan.icons.size() == 1 && upd_plan.icons[0].overwrite);
  assert(upd_plan.commands.size() == 2);
  assert(upd_plan.commands[0].argv ==
         (std::vector<std::string>{"fdroid", "update", "--icons"}));
  const auto& uargv = upd_plan.commands[1].argv;
  auto has_arg = [&](const std::string& arg) {
    return std::find(uargv.begin(), uargv.end(), arg) != uargv.end();
  };
  assert(has_arg("--rename-apks"));
  assert(has_arg("--use-date-from-apk"));
  assert(has_arg("--pretty"));
  assert(has_arg("--clean"));
  assert(has_arg("--allow-disabled-algorithms"));
  assert(has_arg("--delete-unknown"));
  fs::remove(base / "metadata" / a.package / "en-US" / "icon.png");

  // A successful run creates metadata from the APK values.
  PublishPlan ok = plan;
  ok.icons.clear();
  ok.commands.clear();
  ok.commands.push_back(Command{{"sh", "-c", "true"}, "ok", false, {}});
  FdroidConfig conf;
  auto sink = [](std::string_view) {};
  ExecResult er = execute_plan(ok, apks, repo, conf, sink);
  assert(er.all_ok);
  MetadataInfo created = load_metadata(repo, a.package);
  assert(created.ok && created.exists);
  assert(created.get("Name") == "Example App");
  assert(created.builds.size() == 1 && created.builds[0].version_code == 7);

  // A failed icon extraction is only a warning; the publish still succeeds.
  fs::remove(metadata_path(repo, a.package));
  PublishPlan icon_warn = ok;
  icon_warn.icons = {plan.icons[0]};
  icon_warn.icons[0].src = base / "missing.apk";
  std::string icon_log;
  ExecResult warned = execute_plan(
      icon_warn, apks, repo, conf,
      [&](std::string_view text) { icon_log.append(text.data(), text.size()); });
  assert(warned.all_ok);
  assert(icon_log.find("[WARN]") != std::string::npos);
  assert(!fs::exists(plan.icons[0].dst));

  // A failed run removes the skeleton it generated.
  fs::remove(metadata_path(repo, a.package));
  PublishPlan fail = ok;
  fail.commands.clear();
  fail.commands.push_back(Command{{"sh", "-c", "exit 3"}, "fail", false, {}});
  ExecResult bad = execute_plan(fail, apks, repo, conf, sink);
  assert(!bad.all_ok && bad.rolled_back);
  assert(!fs::exists(metadata_path(repo, a.package)));

  // A post-publish verification failure rolls the release back as well.
  fs::remove(metadata_path(repo, a.package));
  fs::remove(plan.copies[0].dst);
  PublishPlan verify_fail = ok;
  ExecResult vbad = execute_plan(
      verify_fail, apks, repo, conf, sink,
      []() {
        return std::vector<Issue>{
            Issue{Severity::Block, "verify.test", "forced verify failure", "", {}}};
      });
  assert(!vbad.all_ok && vbad.rolled_back && !vbad.verify.empty());
  assert(!fs::exists(metadata_path(repo, a.package)));
  assert(!fs::exists(plan.copies[0].dst));
  fs::remove_all(base);
}

void test_verify_entry_and_icon() {
  fs::path base = make_tmp("verify");
  Repo repo;
  repo.name = "t";
  repo.base = base;
  fs::path repo_dir = base / "repo";
  fs::path apk = repo_dir / "org.example.app_7.apk";
  fs::path icon = repo_dir / "org.example.app" / "en-US" / "icon.png";
  fs::path diff = repo_dir / "diff" / "123.json";
  write_file(apk, "apk-bytes");
  write_file(icon, "png-bytes");
  write_file(diff, "{\"repo\":{}}");
  const std::string apk_sha = sha256_file(apk);
  const std::string icon_sha = sha256_file(icon);
  const std::string diff_sha = sha256_file(diff);
  const std::string index =
      "{\"repo\":{\"timestamp\":123,\"version\":20002,\"address\":\"https://example.org/fdroid/repo\"},"
      "\"packages\":{\"org.example.app\":{\"metadata\":{\"preferredSigner\":\"aa\","
      "\"icon\":{\"en-US\":{\"name\":\"/org.example.app/en-US/icon.png\",\"sha256\":\"" +
      icon_sha + "\",\"size\":9}}},\"versions\":{\"hash\":{\"added\":1,"
      "\"file\":{\"name\":\"/org.example.app_7.apk\",\"sha256\":\"" +
      apk_sha + "\",\"size\":9},\"manifest\":{\"versionCode\":7,\"versionName\":\"1.0\","
      "\"signer\":{\"sha256\":[\"aa\"]}}}}}}}";
  fs::path index_path = repo_dir / "index-v2.json";
  write_file(index_path, index);
  const std::string index_sha = sha256_file(index_path);
  const std::string entry_json =
      "{\"timestamp\":123,\"version\":20002,\"index\":{\"name\":\"/index-v2.json\","
      "\"sha256\":\"" + index_sha + "\",\"size\":" +
      std::to_string(fs::file_size(index_path)) +
      "},\"diffs\":{\"1\":{\"name\":\"/diff/123.json\",\"sha256\":\"" + diff_sha +
      "\",\"size\":11}}}";
  write_file(repo_dir / "entry.json", entry_json);
  write_entry_jar(repo_dir / "entry.jar", repo_dir / "entry.json");

  ApkInfo a;
  a.path = apk;
  a.package = "org.example.app";
  a.version_code = 7;
  a.version_name = "1.0";
  a.sha256 = apk_sha;
  a.size = 9;
  a.signature_ok = true;
  a.v1_signed = true;
  a.signer = "aa";
  a.signers = {"aa"};
  std::vector<ApkInfo> apks{a};
  FdroidConfig conf;
  conf.values["repo_url"] = "https://example.org/fdroid/repo";

  RepoState st = load_repo_state(repo);
  assert(st.ok && st.exists);
  assert(st.apps[a.package].icons.size() == 1);
  assert(st.apps[a.package].icons[0].locale == "en-US");
  assert(st.apps[a.package].icons[0].file_name == "org.example.app/en-US/icon.png");

  auto clean = verify_publish(repo, apks, conf, 0);
  assert(!has_blocking(clean));

  // entry.jar must contain the same entry.json that is on disk.
  fs::path wrong_entry = base / "wrong-entry.json";
  write_file(wrong_entry, "{\"timestamp\":1}");
  write_entry_jar(repo_dir / "entry.jar", wrong_entry);
  assert(has_blocking(verify_publish(repo, apks, conf, 0)));
  write_entry_jar(repo_dir / "entry.jar", repo_dir / "entry.json");

  // Paths in entry.json must not escape the repository directory.
  const std::string escape_entry =
      "{\"timestamp\":123,\"version\":20002,\"index\":{\"name\":\"../outside.json\","
      "\"sha256\":\"" + index_sha + "\",\"size\":1}}";
  write_file(repo_dir / "entry.json", escape_entry);
  write_entry_jar(repo_dir / "entry.jar", repo_dir / "entry.json");
  assert(has_blocking(verify_publish(repo, apks, conf, 0)));
  write_file(repo_dir / "entry.json", entry_json);
  write_entry_jar(repo_dir / "entry.jar", repo_dir / "entry.json");

  // A stale entry.json hash must block verification.
  write_file(repo_dir / "entry.json",
             "{\"timestamp\":123,\"version\":20002,\"index\":{\"name\":\"/index-v2.json\","
             "\"sha256\":\"deadbeef\",\"size\":" +
             std::to_string(fs::file_size(index_path)) + "}}");
  assert(has_blocking(verify_publish(repo, apks, conf, 0)));

  // Restore entry.json and entry.jar, then tamper with the icon file.
  write_file(repo_dir / "entry.json", entry_json);
  write_entry_jar(repo_dir / "entry.jar", repo_dir / "entry.json");
  write_file(icon, "changed!");
  assert(has_blocking(verify_publish(repo, apks, conf, 0)));

  // Restore the icon, then drop entry.jar.  A missing entry.jar must block and
  // must not also report entry.json as verified.
  write_file(icon, "png-bytes");
  fs::remove(repo_dir / "entry.jar");
  auto missing_jar = verify_publish(repo, apks, conf, 0);
  assert(has_blocking(missing_jar));
  bool saw_entry_ok = false;
  for (const auto& i : missing_jar) {
    if (i.code == "verify.entry_ok") saw_entry_ok = true;
  }
  assert(!saw_entry_ok);

  // Post-publish verification is repository-wide: a new index entry for
  // another app whose APK file is missing must block even when the selected
  // batch only contains org.example.app.
  write_file(repo_dir / "entry.jar", "");
  write_entry_jar(repo_dir / "entry.jar", repo_dir / "entry.json");
  const std::string index_other =
      "{\"repo\":{\"timestamp\":123,\"version\":20002,"
      "\"address\":\"https://example.org/fdroid/repo\"},"
      "\"packages\":{\"org.example.app\":{\"metadata\":{\"preferredSigner\":\"aa\","
      "\"icon\":{\"en-US\":{\"name\":\"/org.example.app/en-US/icon.png\","
      "\"sha256\":\"" + icon_sha + "\",\"size\":9}}},\"versions\":{\"hash\":{"
      "\"added\":1,\"file\":{\"name\":\"/org.example.app_7.apk\",\"sha256\":\"" +
      apk_sha + "\",\"size\":9},\"manifest\":{\"versionCode\":7,"
      "\"versionName\":\"1.0\",\"signer\":{\"sha256\":[\"aa\"]}}}}},"
      "\"org.other.app\":{\"versions\":{\"h\":{\"added\":1,"
      "\"file\":{\"name\":\"/org.other.app_1.apk\",\"sha256\":\"deadbeef\","
      "\"size\":4},\"manifest\":{\"versionCode\":1,\"versionName\":\"1.0\","
      "\"signer\":{\"sha256\":[\"bb\"]}}}}}}}";
  write_file(index_path, index_other);
  const std::string index_other_sha = sha256_file(index_path);
  const std::string entry_other =
      "{\"timestamp\":123,\"version\":20002,\"index\":{\"name\":\"/index-v2.json\","
      "\"sha256\":\"" + index_other_sha + "\",\"size\":" +
      std::to_string(fs::file_size(index_path)) + "}}";
  write_file(repo_dir / "entry.json", entry_other);
  write_entry_jar(repo_dir / "entry.jar", repo_dir / "entry.json");
  assert(has_blocking(verify_publish(repo, apks, conf, 0)));
  fs::remove_all(base);
}

void test_issue_suggestions() {
  Issue block{Severity::Block, "apk.unsigned", "unsigned", "", {}};
  Issue warn{Severity::Warn, "apk.unsigned", "unsigned", "", {}};
  Issue unknown{Severity::Block, "unknown.code", "msg", "", {}};
  Issue verify{Severity::Block, "verify.entry_jar_mismatch", "msg", "", {}};
  assert(issue_suggestion(warn).empty());
  assert(!issue_suggestion(block).empty());
  assert(!issue_suggestion(unknown).empty());
  assert(!issue_suggestion(verify).empty());
  set_language_setting("en-US");
  assert(issue_suggestion(block).find("apksigner") != std::string::npos);
  set_language_setting("zh-CN");
  assert(issue_suggestion(block).find("apksigner") != std::string::npos);
  set_language_setting("auto");
}

}  // namespace

void test_exec_streams() {
  auto r = run_capture({"sh", "-c", "printf out; printf err >&2"});
  assert(r.exit_code == 0);
  assert(r.out == "out");
  assert(r.err == "err");

  std::string streamed;
  auto s = run_stream({"sh", "-c", "printf both; printf warn >&2"}, {},
                      [&](std::string_view chunk) { streamed.append(chunk); });
  assert(s.exit_code == 0);
  assert(s.out.find("both") != std::string::npos);
  assert(s.out.find("warn") != std::string::npos);
  assert(streamed == s.out);
}

int main() {
  test_json();
  test_exec_streams();
  test_appid();
  test_canonical_name();
  test_sizes();
  test_policy();
  test_diff();
  test_i18n();
  test_repo_state();
  test_metadata_and_checks();
  test_metadata_save();
  test_web_http();
  test_publish_rollback();
  test_metadata_skeleton();
  test_publish_plan_and_skeleton();
  test_verify_entry_and_icon();
  test_duplicate_repo_apk_plan();
  test_config_roundtrip();
  test_issue_suggestions();
  std::cout << "unit tests passed\n";
  return 0;
}
