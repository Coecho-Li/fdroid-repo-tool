#include "pages.hpp"

#include <sstream>

#include "checks.hpp"
#include "diff.hpp"
#include "i18n.hpp"
#include "web/http.hpp"

namespace frt::web {
namespace {

using std::string;
using std::vector;

const char* kStyle = R"CSS(
:root{color-scheme:light dark;--bg:#f7f7f8;--fg:#18181b;--mut:#5f6368;--line:#d7d7db;
--card:#fff;--accent:#2563eb;--bad:#b91c1c;--warn:#a16207;--ok:#15803d;--code:#f1f1f4}
@media (prefers-color-scheme:dark){:root{--bg:#101014;--fg:#e8e8ec;--mut:#a1a1aa;
--line:#2c2c33;--card:#17171c;--accent:#7aa2ff;--bad:#f87171;--warn:#fbbf24;
--ok:#4ade80;--code:#1d1d23}}
*{box-sizing:border-box}
body{margin:0;background:var(--bg);color:var(--fg);font:15px/1.5 system-ui,-apple-system,
"Segoe UI",Roboto,"Noto Sans CJK SC",sans-serif}
header{border-bottom:1px solid var(--line);padding:.8rem 1.2rem;display:flex;gap:1rem;
align-items:baseline;flex-wrap:wrap}
header .brand{font-weight:700}
header a{color:inherit;text-decoration:none}
header nav a{color:var(--accent);margin-right:.9rem}
main{max-width:1100px;margin:0 auto;padding:1.2rem}
h1{font-size:1.35rem;margin:.2rem 0 1rem}
h2{font-size:1.1rem;margin:1.6rem 0 .6rem}
a{color:var(--accent)}
table{width:100%;border-collapse:collapse;background:var(--card);border:1px solid var(--line);
border-radius:8px;overflow:hidden}
th,td{padding:.5rem .65rem;border-bottom:1px solid var(--line);text-align:left;
vertical-align:top}
th{font-size:.85rem;color:var(--mut);font-weight:600}
tr:last-child td{border-bottom:none}
code,.mono{font-family:ui-monospace,SFMono-Regular,Menlo,Consolas,monospace;font-size:.88em}
.muted{color:var(--mut)}
.badge{display:inline-block;padding:.05rem .45rem;border-radius:999px;font-size:.78rem;
border:1px solid var(--line);white-space:nowrap}
.badge.ok{color:var(--ok);border-color:var(--ok)}
.badge.warn{color:var(--warn);border-color:var(--warn)}
.badge.bad{color:var(--bad);border-color:var(--bad)}
.card{background:var(--card);border:1px solid var(--line);border-radius:8px;padding:1rem}
.notice{border-left:4px solid var(--ok);background:var(--card);padding:.6rem .8rem;
margin-bottom:1rem}
.error{border-left:4px solid var(--bad);background:var(--card);padding:.6rem .8rem;
margin-bottom:1rem}
form.grid{display:grid;grid-template-columns:180px 1fr;gap:.55rem .9rem;align-items:start}
form.grid label{padding-top:.45rem;color:var(--mut)}
input[type=text],textarea,select{width:100%;padding:.45rem .55rem;border:1px solid var(--line);
border-radius:6px;background:var(--bg);color:var(--fg);font:inherit}
textarea{min-height:7rem;resize:vertical}
.actions{margin-top:1rem;display:flex;gap:.7rem;align-items:center;flex-wrap:wrap}
button{font:inherit;padding:.45rem .9rem;border-radius:6px;border:1px solid var(--accent);
background:var(--accent);color:#fff;cursor:pointer}
button.secondary{background:transparent;color:var(--accent)}
button:disabled{opacity:.45;cursor:not-allowed}
ul.issues{list-style:none;padding:0;margin:0}
ul.issues li{padding:.3rem 0;border-bottom:1px solid var(--line)}
ul.issues li:last-child{border-bottom:none}
ul.issues .detail{color:var(--mut);font-size:.9rem;margin-left:1.1rem}
ul.issues .hint{color:var(--accent);font-size:.9rem;margin-left:1.1rem}
pre.log{background:var(--code);padding:.8rem;border-radius:8px;overflow:auto;
max-height:65vh;white-space:pre-wrap;word-break:break-word}
pre.diff{background:var(--code);padding:.8rem;border-radius:8px;overflow:auto;
max-height:50vh;font-size:.85rem}
.kv{display:grid;grid-template-columns:max-content 1fr;gap:.2rem .8rem;margin:.4rem 0}
.kv dt{color:var(--mut)}
.kv dd{margin:0}
.css-note{display:none}
)CSS";

string sev_class(Severity s) {
  switch (s) {
    case Severity::Block: return "bad";
    case Severity::Warn: return "warn";
    default: return "ok";
  }
}

string sev_label(Severity s) {
  switch (s) {
    case Severity::Block: return tr("web.sev_block");
    case Severity::Warn: return tr("web.sev_warn");
    default: return tr("web.sev_ok");
  }
}

string issues_html(const vector<Issue>& issues, bool include_ok) {
  std::ostringstream os;
  os << "<ul class=\"issues\">";
  bool any = false;
  for (const auto& i : issues) {
    if (i.sev == Severity::Ok && !include_ok) continue;
    any = true;
    os << "<li><span class=\"badge " << sev_class(i.sev) << "\">" << html_escape(sev_label(i.sev))
       << "</span> " << html_escape(i.msg);
    if (!i.detail.empty() && i.detail != i.msg) {
      os << "<div class=\"detail\">" << html_escape(i.detail) << "</div>";
    }
    const std::string hint = issue_suggestion(i);
    if (!hint.empty()) {
      os << "<div class=\"hint\">" << html_escape(trf("issue.suggestion", hint)) << "</div>";
    }
    os << "</li>";
  }
  if (!any) os << "<li class=\"muted\">" << html_escape(tr("common.none")) << "</li>";
  os << "</ul>";
  return os.str();
}

string shell(const string& title, const string& body) {
  std::ostringstream os;
  os << "<!doctype html><html lang=\"" << (current_language() == Lang::Zh ? "zh-CN" : "en")
     << "\"><head><meta charset=\"utf-8\">"
     << "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
     << "<title>" << html_escape(title) << " · " << html_escape(tr("app.title")) << "</title>"
     << "<style>" << kStyle << "</style></head><body>";
  os << "<header><span class=\"brand\"><a href=\"/\">" << html_escape(tr("app.title"))
     << "</a></span><nav><a href=\"/\">" << html_escape(tr("web.nav_home"))
     << "</a><a href=\"/new\">" << html_escape(tr("web.nav_new")) << "</a></nav><span "
     << "class=\"muted mono\">" << html_escape(language_code()) << "</span></header>";
  os << "<main>" << body << "</main></body></html>";
  return os.str();
}

string banner(const string& notice, const string& error) {
  std::ostringstream os;
  if (!error.empty()) os << "<div class=\"error\">" << html_escape(error) << "</div>";
  if (!notice.empty()) os << "<div class=\"notice\">" << html_escape(notice) << "</div>";
  return os.str();
}

string form_fields(const FormFields& f, bool editing) {
  auto field = [](const char* label_key, const char* name, const string& value,
                  bool textarea = false) {
    std::ostringstream os;
    os << "<label for=\"" << name << "\">" << html_escape(tr(label_key)) << "</label>";
    if (textarea) {
      os << "<textarea id=\"" << name << "\" name=\"" << name << "\">"
         << html_escape(value) << "</textarea>";
    } else {
      os << "<input type=\"text\" id=\"" << name << "\" name=\"" << name << "\" value=\""
         << html_escape(value) << "\">";
    }
    return os.str();
  };
  std::ostringstream os;
  os << "<div class=\"grid\">";
  os << field("web.field_name", "name", f.name);
  os << field("web.field_summary", "summary", f.summary);
  os << field("web.field_description", "description", f.description, true);
  os << field("web.field_license", "license", f.license);
  os << field("web.field_categories", "categories", f.categories);
  os << field("web.field_source_code", "source_code", f.source_code);
  os << field("web.field_issue_tracker", "issue_tracker", f.issue_tracker);
  os << field("web.field_website", "website", f.website);
  os << field("web.field_author", "author_name", f.author_name);
  os << "</div>";
  os << "<p class=\"muted\">" << html_escape(tr("web.categories_hint")) << "</p>";
  os << "<p class=\"muted\">" << html_escape(tr("web.save_rewrite_hint")) << "</p>";
  if (!editing) {
    os << "<p class=\"muted\">" << html_escape(tr("web.new_hint")) << "</p>";
  }
  return os.str();
}

string app_table(const vector<AppRow>& apps) {
  if (apps.empty()) {
    return "<p class=\"muted\">" + html_escape(tr("web.no_incoming")) + "</p>";
  }
  std::ostringstream os;
  os << "<table><thead><tr><th>" << html_escape(tr("web.app"))
     << "</th><th>" << html_escape(tr("web.version"))
     << "</th><th>" << html_escape(tr("web.status"))
     << "</th><th>" << html_escape(tr("web.size"))
     << "</th><th>" << html_escape(tr("web.metadata"))
     << "</th><th>" << html_escape(tr("web.actions")) << "</th></tr></thead><tbody>";
  for (const auto& a : apps) {
    string id = url_encode(a.appid);
    os << "<tr><td><div class=\"mono\">" << html_escape(a.appid) << "</div>";
    if (!a.name.empty()) os << "<div class=\"muted\">" << html_escape(a.name) << "</div>";
    os << "</td><td>" << html_escape(a.version_name.empty() ? "?" : a.version_name)
       << " <span class=\"muted mono\">(" << a.version_code << ")</span></td><td>"
       << html_escape(a.status) << "</td><td class=\"mono\">" << html_escape(a.apk_size)
       << "</td><td>";
    if (a.has_metadata) {
      os << "<span class=\"badge ok\">" << html_escape(tr("web.meta_yes")) << "</span>";
    } else {
      os << "<span class=\"badge warn\">" << html_escape(tr("web.meta_no")) << "</span>";
    }
    os << "</td><td>";
    if (a.has_metadata) {
      os << "<a href=\"/app/" << id << "\">" << html_escape(tr("web.edit")) << "</a>";
    } else {
      os << "<a href=\"/new?appid=" << id << "\">" << html_escape(tr("web.create")) << "</a>";
    }
    if (a.apk_ok) {
      os << " · <a href=\"/preview/" << id << "\">" << html_escape(tr("web.preview"))
         << "</a>";
    }
    os << "</td></tr>";
  }
  os << "</tbody></table>";
  return os.str();
}

}  // namespace

string page_home(const HomeView& view) {
  std::ostringstream body;
  body << banner(view.notice, view.error);
  body << "<h1>" << html_escape(tr("web.title")) << "</h1>";
  body << "<div class=\"card\"><dl class=\"kv\"><dt>" << html_escape(tr("web.repo"))
       << "</dt><dd class=\"mono\">" << html_escape(view.repo_name)
       << "</dd><dt>" << html_escape(tr("web.artifacts"))
       << "</dt><dd class=\"mono\">" << html_escape(view.artifacts)
       << "</dd></dl><div class=\"actions\"><a href=\"/?rescan=1\">"
       << html_escape(tr("web.rescan")) << "</a></div></div>";

  body << "<h2>" << html_escape(tr("web.incoming")) << "</h2>";
  body << app_table(view.apps);

  body << "<h2>" << html_escape(tr("web.published")) << "</h2>";
  if (view.published.empty()) {
    body << "<p class=\"muted\">" << html_escape(tr("web.no_published")) << "</p>";
  } else {
    body << "<table><thead><tr><th>" << html_escape(tr("web.app"))
         << "</th><th>" << html_escape(tr("web.latest"))
         << "</th><th>" << html_escape(tr("web.versions"))
         << "</th><th>" << html_escape(tr("web.signer")) << "</th></tr></thead><tbody>";
    for (const auto& p : view.published) {
      body << "<tr><td><div class=\"mono\">" << html_escape(p.appid) << "</div>";
      if (!p.name.empty()) body << "<div class=\"muted\">" << html_escape(p.name) << "</div>";
      body << "</td><td class=\"mono\">" << p.latest_version_code << "</td><td>"
           << p.versions << "</td><td class=\"mono\">" << html_escape(p.signer)
           << "</td></tr>";
    }
    body << "</tbody></table>";
  }
  return shell(tr("web.title"), body.str());
}

string page_new(const NewView& view) {
  std::ostringstream body;
  body << "<h1>" << html_escape(tr("web.new_title")) << "</h1>";
  for (const auto& e : view.errors) body << "<div class=\"error\">" << html_escape(e) << "</div>";

  if (view.chooser) {
    body << "<p class=\"muted\">" << html_escape(tr("web.pick_hint")) << "</p>";
    if (view.choices.empty()) {
      body << "<p class=\"muted\">" << html_escape(tr("web.no_incoming")) << "</p>";
    } else {
      body << "<table><thead><tr><th>" << html_escape(tr("web.app"))
           << "</th><th>" << html_escape(tr("web.version"))
           << "</th><th>" << html_escape(tr("web.size"))
           << "</th><th>" << html_escape(tr("web.metadata"))
           << "</th><th></th></tr></thead><tbody>";
      for (const auto& a : view.choices) {
        body << "<tr><td><div class=\"mono\">" << html_escape(a.appid) << "</div>";
        if (!a.name.empty()) body << "<div class=\"muted\">" << html_escape(a.name) << "</div>";
        body << "</td><td>" << html_escape(a.version_name) << " <span class=\"muted mono\">("
             << a.version_code << ")</span></td><td class=\"mono\">" << html_escape(a.apk_size)
             << "</td><td>";
        body << (a.has_metadata ? "<span class=\"badge ok\">" + html_escape(tr("web.meta_yes")) +
                                      "</span>"
                                : "<span class=\"badge warn\">" +
                                      html_escape(tr("web.meta_no")) + "</span>");
        body << "</td><td>";
        if (a.has_metadata) {
          body << "<a href=\"/app/" << url_encode(a.appid) << "\">"
               << html_escape(tr("web.edit")) << "</a>";
        } else {
          body << "<a href=\"/new?appid=" << url_encode(a.appid) << "\">"
               << html_escape(tr("web.create")) << "</a>";
        }
        body << "</td></tr>";
      }
      body << "</tbody></table>";
    }
    return shell(tr("web.new_title"), body.str());
  }

  body << "<div class=\"card\"><dl class=\"kv\"><dt>" << html_escape(tr("web.app"))
       << "</dt><dd class=\"mono\">" << html_escape(view.appid)
       << "</dd><dt>" << html_escape(tr("web.version"))
       << "</dt><dd class=\"mono\">" << html_escape(view.version_name) << " ("
       << view.version_code << ")</dd></dl></div>";
  body << "<form method=\"post\" action=\"/new\">";
  body << "<input type=\"hidden\" name=\"appid\" value=\"" << html_escape(view.appid) << "\">";
  body << form_fields(view.fields, false);
  body << "<div class=\"actions\"><button type=\"submit\">" << html_escape(tr("web.save"))
       << "</button><a href=\"/\">" << html_escape(tr("common.cancel")) << "</a></div>";
  body << "</form>";
  return shell(tr("web.new_title"), body.str());
}

string page_app(const AppView& view) {
  std::ostringstream body;
  body << banner(view.notice, view.error);
  body << "<h1 class=\"mono\">" << html_escape(view.appid) << "</h1>";
  for (const auto& e : view.errors) body << "<div class=\"error\">" << html_escape(e) << "</div>";

  body << "<form method=\"post\" action=\"/app/" << url_encode(view.appid) << "\">";
  body << form_fields(view.fields, true);
  body << "<div class=\"actions\"><button type=\"submit\">" << html_escape(tr("web.save"))
       << "</button><a href=\"/\">" << html_escape(tr("common.back")) << "</a></div>";
  body << "</form>";

  body << "<h2>" << html_escape(tr("web.versions_incoming")) << "</h2>";
  if (view.versions.empty()) {
    body << "<p class=\"muted\">" << html_escape(tr("web.no_versions")) << "</p>";
  } else {
    body << "<table><thead><tr><th>" << html_escape(tr("web.version"))
         << "</th><th>" << html_escape(tr("web.size"))
         << "</th><th>" << html_escape(tr("web.signer"))
         << "</th><th>" << html_escape(tr("web.status"))
         << "</th><th></th></tr></thead><tbody>";
    for (const auto& v : view.versions) {
      body << "<tr><td class=\"mono\">" << v.version_code;
      if (!v.version_name.empty()) body << " <span class=\"muted\">" << html_escape(v.version_name)
                                        << "</span>";
      body << "</td><td class=\"mono\">" << html_escape(v.size)
           << "</td><td class=\"mono\">" << html_escape(v.signer) << "</td><td>";
      if (v.published) {
        body << "<span class=\"badge ok\">" << html_escape(tr("web.published_badge"))
             << "</span>";
      } else {
        body << "<span class=\"badge warn\">" << html_escape(tr("web.pending")) << "</span>";
      }
      body << "</td><td><a href=\"/preview/" << url_encode(view.appid) << "\">"
           << html_escape(tr("web.preview")) << "</a></td></tr>";
    }
    body << "</tbody></table>";
  }

  if (!view.published_versions.empty()) {
    body << "<h2>" << html_escape(tr("web.versions_published")) << "</h2>";
    body << "<table><thead><tr><th>" << html_escape(tr("web.version"))
         << "</th><th>" << html_escape(tr("web.size"))
         << "</th><th>" << html_escape(tr("web.signer")) << "</th></tr></thead><tbody>";
    for (const auto& v : view.published_versions) {
      body << "<tr><td class=\"mono\">" << v.version_code;
      if (!v.version_name.empty()) body << " <span class=\"muted\">" << html_escape(v.version_name)
                                        << "</span>";
      body << "</td><td class=\"mono\">" << html_escape(v.size)
           << "</td><td class=\"mono\">" << html_escape(v.signer) << "</td></tr>";
    }
    body << "</tbody></table>";
  }
  return shell(view.appid, body.str());
}

string page_preview(const PreviewView& view) {
  std::ostringstream body;
  body << banner(view.notice, view.error);
  body << "<h1>" << html_escape(tr("web.preview_title")) << " <span class=\"mono\">"
       << html_escape(view.id) << "</span></h1>";
  body << "<p><a href=\"/app/" << url_encode(view.id) << "\">"
       << html_escape(tr("web.edit")) << "</a></p>";

  body << "<div class=\"card\"><table><thead><tr><th>" << html_escape(tr("web.version"))
       << "</th><th>" << html_escape(tr("web.size"))
       << "</th><th>" << html_escape(tr("web.file")) << "</th></tr></thead><tbody>";
  for (const auto& a : view.apks) {
    body << "<tr><td class=\"mono\">" << a.version_code;
    if (!a.version_name.empty()) body << " <span class=\"muted\">" << html_escape(a.version_name)
                                      << "</span>";
    body << "</td><td class=\"mono\">" << html_escape(a.size)
         << "</td><td class=\"mono\">" << html_escape(a.apk_path) << "</td></tr>";
  }
  body << "</tbody></table></div>";

  body << "<div class=\"actions\">";
  if (view.blocked) {
    body << "<span class=\"badge bad\">" << html_escape(tr("web.blocked_hint")) << "</span>";
  } else {
    body << "<form method=\"post\" action=\"/publish\"><input type=\"hidden\" name=\"appid\" "
         << "value=\"" << html_escape(view.id) << "\"><button type=\"submit\">"
         << html_escape(tr("web.publish_now")) << "</button></form>";
  }
  body << "<span class=\"muted\">"
       << html_escape(trf("cli.issues", view.blocks, view.warns, view.oks)) << "</span></div>";

  body << "<h2>" << html_escape(tr("ui.tab_checks")) << "</h2>";
  body << issues_html(view.issues, false);
  body << "<h2>" << html_escape(tr("preflight.title")) << "</h2>";
  body << issues_html(view.preflight, false);

  body << "<h2>" << html_escape(tr("diff.title")) << "</h2>";
  body << "<pre class=\"diff\">" << html_escape(view.diff) << "</pre>";

  body << "<h2>" << html_escape(tr("cli.plan")) << "</h2><pre class=\"diff\">";
  for (const auto& line : view.plan) body << html_escape(line) << "\n";
  body << "</pre>";
  return shell(tr("web.preview_title"), body.str());
}

string page_job(const JobView& view) {
  std::ostringstream body;
  std::ostringstream head;
  if (view.running) {
    head << "<meta http-equiv=\"refresh\" content=\"2\">";
  }
  body << "<h1>" << html_escape(tr("web.job_title")) << " <span class=\"mono\">"
       << html_escape(view.id) << "</span></h1>";
  if (view.running) {
    body << "<div class=\"notice\">" << html_escape(tr("web.job_running")) << "</div>";
  } else if (view.ok) {
    body << "<div class=\"notice\">" << html_escape(tr("web.job_done")) << "</div>";
  } else {
    body << "<div class=\"error\">" << html_escape(view.error.empty() ? tr("web.job_failed")
                                                                    : view.error)
         << "</div>";
    if (view.rolled_back) {
      body << "<div class=\"error\">" << html_escape(tr("publish.rolled_back")) << "</div>";
    }
  }
  body << "<p><a href=\"/\">" << html_escape(tr("web.nav_home")) << "</a></p>";
  if (!view.verify.empty()) {
    body << "<h2>" << html_escape(tr("verify.title")) << "</h2>";
    body << issues_html(view.verify, true);
  }
  body << "<h2>" << html_escape(tr("ui.log")) << "</h2>";
  body << "<pre class=\"log\">" << html_escape(view.log) << "</pre>";
  string page = shell(tr("web.job_title"), body.str());
  if (!view.running) return page;
  string marker = "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">";
  auto pos = page.find(marker);
  if (pos != string::npos) page.insert(pos + marker.size(), head.str());
  return page;
}

string page_message(const string& title, const string& body_text) {
  std::ostringstream body;
  body << "<h1>" << html_escape(title) << "</h1><p>" << html_escape(body_text)
       << "</p><p><a href=\"/\">" << html_escape(tr("web.nav_home")) << "</a></p>";
  return shell(title, body.str());
}

}  // namespace frt::web
