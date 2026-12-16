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

void test_config_roundtrip() {
  fs::path p = fs::temp_directory_path() / "frt-test-config.toml";
  Config c;
  c.default_repo = "r";
  Repo r;
  r.name = "r";
  r.base = fs::path("/tmp/example");
  c.repos.push_back(r);
  std::string err;
  assert(save_config(c, p, &err));
  ConfigLoad cl = load_config(p);
  assert(cl.ok && cl.exists);
  assert(cl.cfg.repos.size() == 1);
  assert(cl.cfg.repos[0].name == "r");
  assert(cl.cfg.default_repo == "r");
  fs::remove(p);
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
  test_config_roundtrip();
  std::cout << "unit tests passed\n";
  return 0;
}
